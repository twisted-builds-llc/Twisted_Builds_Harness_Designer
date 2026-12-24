// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/FileFolders.h"

#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QStringList>

namespace tbh::app::fileFolders {

namespace {

constexpr auto kLastExportKey = "files/lastExportFolder";
constexpr auto kHarnessFolderKey = "files/harnessFolder";
constexpr auto kPictureFolderKey = "files/pictureFolder";
// Harness path, export folder, harness path, export folder...: the latest first.
constexpr auto kExportFoldersKey = "files/exportFolders";
constexpr qsizetype kMaxHarnesses = 30;

bool usable(const QString &folder)
{
    return !folder.isEmpty() && QFileInfo(folder).isDir();
}

QString absolute(const QString &path)
{
    return path.isEmpty() ? QString() : QFileInfo(path).absoluteFilePath();
}

} // namespace

QString exportFolder(const QString &harnessPath)
{
    const QSettings settings;
    if (harnessPath.isEmpty()) {
        const QString last = settings.value(QLatin1StringView(kLastExportKey)).toString();
        return usable(last) ? last : QDir::homePath();
    }
    const QString harness = absolute(harnessPath);
    const QStringList pairs = settings.value(QLatin1StringView(kExportFoldersKey)).toStringList();
    for (qsizetype i = 0; i + 1 < pairs.size(); i += 2) {
        if (pairs[i] == harness && usable(pairs[i + 1]))
            return pairs[i + 1];
    }
    return QFileInfo(harness).absolutePath();
}

void rememberExport(const QString &harnessPath, const QString &folder)
{
    QSettings settings;
    settings.setValue(QLatin1StringView(kLastExportKey), folder);
    if (harnessPath.isEmpty())
        return;
    const QString harness = absolute(harnessPath);
    const QStringList old = settings.value(QLatin1StringView(kExportFoldersKey)).toStringList();
    QStringList pairs{harness, folder};
    for (qsizetype i = 0; i + 1 < old.size() && pairs.size() < 2 * kMaxHarnesses; i += 2) {
        if (old[i] != harness)
            pairs << old[i] << old[i + 1];
    }
    settings.setValue(QLatin1StringView(kExportFoldersKey), pairs);
}

QString harnessFolder()
{
    const QString last = QSettings().value(QLatin1StringView(kHarnessFolderKey)).toString();
    return usable(last) ? last : QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
}

void rememberHarness(const QString &harnessPath)
{
    QSettings().setValue(QLatin1StringView(kHarnessFolderKey), QFileInfo(harnessPath).absolutePath());
}

QString pictureFolder()
{
    const QString last = QSettings().value(QLatin1StringView(kPictureFolderKey)).toString();
    return usable(last) ? last : QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
}

void rememberPicture(const QString &path)
{
    QSettings().setValue(QLatin1StringView(kPictureFolderKey), QFileInfo(path).absolutePath());
}

} // namespace tbh::app::fileFolders
