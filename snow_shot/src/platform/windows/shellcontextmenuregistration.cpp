#include "snow_shot/platform/windows/shellcontextmenuregistration.h"

#include "snow_shot/app/edition.h"
#include "snow_shot/app/supportedpinfiles.h"

#include <QCoreApplication>
#include <QDir>
#include <QJsonArray>
#include <QJsonObject>

#include <algorithm>
#include <utility>

namespace snow_shot::platform::windows {
namespace {
QString contextMenuText(const char* source) {
    return QCoreApplication::translate("ShellContextMenuRegistration", source);
}

QString corporateDisabledError() {
    return contextMenuText(QT_TRANSLATE_NOOP(
        "ShellContextMenuRegistration",
        "Windows Explorer context menu integration is disabled by corporate offline policy"));
}
} // namespace

ShellContextMenuRegistration::ShellContextMenuRegistration()
    : ShellContextMenuRegistration(Options{}) {}

ShellContextMenuRegistration::ShellContextMenuRegistration(Options options)
    : m_classesRoot(std::move(options.classesRoot)),
      m_associationsRoot(),
      m_executable(QDir::toNativeSeparators(
          QDir::cleanPath(options.executablePath.isEmpty() ? QCoreApplication::applicationFilePath()
                                                           : options.executablePath))),
      m_productId(options.productId.isEmpty() ? app::edition::productId() : options.productId),
      m_verbName(options.verbName.isEmpty() ? app::edition::registryName() + QStringLiteral(".Edit")
                                            : options.verbName),
      m_registry(std::move(options.registry)),
      m_packagedPreferencePath(std::move(options.packagedPreferencePath)) {
    const auto extensions = options.fileExtensions.isEmpty() ? app::supportedPinFileExtensions()
                                                             : std::move(options.fileExtensions);
    for (auto extension : extensions) {
        extension = extension.toLower();
        if (!extension.startsWith(QLatin1Char('.')))
            extension.prepend(QLatin1Char('.'));
        if (extension.size() > 1 &&
            std::all_of(extension.cbegin() + 1, extension.cend(),
                        [](QChar character) { return character.isLetterOrNumber(); }) &&
            !m_extensions.contains(extension))
            m_extensions.append(extension);
    }
}

bool ShellContextMenuRegistration::isSupported() {
    return false;
}

ShellContextMenuMode ShellContextMenuRegistration::modeFromValue(const QString& value) {
    if (value == QStringLiteral("image_files"))
        return ShellContextMenuMode::ImageAndDocumentFiles;
    if (value == QStringLiteral("images_only"))
        return ShellContextMenuMode::ImageFiles;
    return ShellContextMenuMode::Disabled;
}

QString ShellContextMenuRegistration::legacyClassPath(size_t index) const {
    Q_UNUSED(index);
    return {};
}

QString ShellContextMenuRegistration::actionPath(size_t index, const QString& extension) const {
    Q_UNUSED(index);
    Q_UNUSED(extension);
    return {};
}

ShellMenuPreferences
ShellContextMenuRegistration::preferences(const QMap<QString, QJsonValue>& values) {
    ShellMenuPreferences result;
    result.mode =
        modeFromValue(values.value(QStringLiteral("system/context_menu_mode")).toString());
    result.merge = values.value(QStringLiteral("system/context_menu_merge")).toBool();
    const auto options = values.value(QStringLiteral("system/context_menu_options")).toArray();
    for (size_t i = 0; i < shellActionIds.size(); ++i) {
        const auto id = QString::fromLatin1(shellActionIds[i]);
        const auto bindings =
            values.value(QStringLiteral("context_menu_shortcuts/") + id).toArray();
        const auto key =
            bindings.isEmpty()
                ? QString{}
                : bindings.first().toObject().value(QStringLiteral("portable")).toString();
        result.actions[i] = !options.contains(id) ? '-'
                            : key.isEmpty()       ? '.'
                                                  : key.front().toLatin1();
    }
    return result;
}

bool ShellContextMenuRegistration::ownedByProduct(const ShellContextMenuRegistryKey& key) const {
    Q_UNUSED(key);
    return false;
}

ShellContextMenuRegistrationSnapshot ShellContextMenuRegistration::snapshot() const {
    ShellContextMenuRegistrationSnapshot result;
    result.valid = true;
    return result;
}

bool ShellContextMenuRegistration::apply(const ShellMenuPreferences& prefs,
                                         const ShellContextMenuRegistrationSnapshot& previous,
                                         QString* error) const {
    Q_UNUSED(previous);
    if (prefs.mode == ShellContextMenuMode::Disabled) {
        return true;
    }
    if (error != nullptr) {
        *error = corporateDisabledError();
    }
    return false;
}

ShellContextMenuResult
ShellContextMenuRegistration::refreshLabels(const ShellMenuPreferences& prefs) const {
    Q_UNUSED(prefs);
    return {true, {}};
}

bool ShellContextMenuRegistration::restore(const ShellContextMenuRegistrationSnapshot& previous,
                                           QString* error) const {
    if (!previous.valid) {
        if (error != nullptr) {
            *error = contextMenuText(
                QT_TRANSLATE_NOOP("ShellContextMenuRegistration",
                                  "Could not read the Windows context menu registration"));
        }
        return false;
    }
    return true;
}

ShellContextMenuResult ShellContextMenuRegistration::changePackagedMode(
    const ShellMenuPreferences& prefs, const std::function<bool()>& commitPreference) const {
    return change(prefs, commitPreference);
}

ShellContextMenuResult
ShellContextMenuRegistration::change(const ShellMenuPreferences& prefs,
                                     const std::function<bool()>& commitPreference) const {
    if (prefs.mode != ShellContextMenuMode::Disabled) {
        return {false, corporateDisabledError()};
    }
    if (commitPreference && !commitPreference()) {
        return {false,
                contextMenuText(QT_TRANSLATE_NOOP(
                    "ShellContextMenuRegistration",
                    "Could not save the Windows context menu preference"))};
    }
    return {true, {}};
}

} // namespace snow_shot::platform::windows
