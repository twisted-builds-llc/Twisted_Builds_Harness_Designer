// SPDX-License-Identifier: GPL-3.0-or-later
#include "LibraryStore.h"

#include "io/HarnessJson.h"
#include "io/TbhFile.h"
#include "model/Library.h"

#include <QCollator>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include "Portable.h"

#include <QStandardPaths>

#include <algorithm>

namespace tbh::app::libraryStore {

using namespace Qt::StringLiterals;

namespace {
// Translation context for this file (picked up by lupdate).
class Tr
{
    Q_DECLARE_TR_FUNCTIONS(tbh::app::LibraryStore)
};
} // namespace

namespace {

// v0.1.1: set once the seed connector parts had been added to an existing user library.
constexpr auto kConnectorPartsSeededKey = "library/connectorPartsSeeded";
// Since v0.1.2: every seed entry (seedEntryKeys()) a user library has been given, so seed
// entries added in a later version reach it once, and entries the user deleted stay deleted.
constexpr auto kSeedEntriesOfferedKey = "library/seedEntriesOffered";

// The seed entries offered before kSeedEntriesOfferedKey existed: wire types and sleevings
// (in every library since v0.1.0), plus the connector parts if v0.1.1 had added them.
QSet<QString> offeredBeforeV012()
{
    QFile file(QStringLiteral(":/default-library/seeded-before-0.1.2.json"));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QJsonObject history = QJsonDocument::fromJson(file.readAll()).object();
    QStringList versions{QStringLiteral("v0.1.0")};
    if (QSettings().value(QLatin1StringView(kConnectorPartsSeededKey)).toBool())
        versions << QStringLiteral("v0.1.1");
    QSet<QString> keys;
    for (const QString &version : versions)
        for (const QJsonValue &key : history.value(version).toArray())
            keys.insert(key.toString());
    return keys;
}

void setOffered(const QSet<QString> &keys)
{
    QStringList list(keys.begin(), keys.end());
    list.sort();
    QSettings().setValue(QLatin1StringView(kSeedEntriesOfferedKey), list);
}

} // namespace

QStringList seedEntryKeys(const Library &library)
{
    QStringList keys;
    for (const WireType &t : library.wireTypes)
        keys << u"wireType:"_s + t.id;
    for (const Sleeving &s : library.sleevings) {
        keys << u"sleeving:"_s + s.id;
        // The adhesive-lined flag added to heat shrink users may already have (v0.1.3).
        if (s.adhesiveLined)
            keys << u"adhesiveLined:"_s + s.id;
    }
    for (const ConnectorPart &c : library.connectorParts) {
        keys << u"connector:"_s + c.partNumber;
        // Accessories added to a housing users may already have (wedgelocks, v0.1.3).
        if (!c.accessories.empty())
            keys << u"accessories:"_s + c.partNumber;
    }
    for (const PinPart &p : library.pinParts) {
        const char *kind = p.kind == PinPartKind::Seal ? "seal" : p.kind == PinPartKind::Plug ? "plug" : "terminal";
        keys << QLatin1StringView(kind) + u':' + p.partNumber;
        // TE's mm2 ratings added to contacts users may already have (v0.1.3).
        if (p.kind == PinPartKind::Terminal && (p.wireMinMm2 || p.wireMaxMm2))
            keys << u"metricRating:"_s + p.partNumber;
    }
    for (const BootPart &b : library.bootParts)
        keys << u"boot:"_s + b.partNumber;
    for (const IdentPart &p : library.identParts)
        keys << u"ident:"_s + QString::number(p.digit) + u'/' + p.partNumber;
    for (const CoaxPart &p : library.coaxParts)
        keys << u"coax:"_s + p.partNumber;
    for (const SplicePart &p : library.spliceParts)
        keys << u"splice:"_s + p.partNumber;
    return keys;
}

Library withNewSeedEntries(const Library &library, const Library &seed)
{
    const QSettings settings;
    QSet<QString> offered;
    if (settings.contains(QLatin1StringView(kSeedEntriesOfferedKey))) {
        const QStringList list = settings.value(QLatin1StringView(kSeedEntriesOfferedKey)).toStringList();
        offered = QSet<QString>(list.begin(), list.end());
    } else {
        offered = offeredBeforeV012();
    }
    // Only entries never offered; mergeLibraries() keeps the user's entry where ids clash.
    Library fresh;
    auto isNew = [&](const QString &key) { return !offered.contains(key); };
    for (const WireType &t : seed.wireTypes)
        if (isNew(u"wireType:"_s + t.id))
            fresh.wireTypes.push_back(t);
    for (const Sleeving &s : seed.sleevings)
        if (isNew(u"sleeving:"_s + s.id))
            fresh.sleevings.push_back(s);
    for (const ConnectorPart &c : seed.connectorParts)
        if (isNew(u"connector:"_s + c.partNumber))
            fresh.connectorParts.push_back(c);
    for (const BootPart &b : seed.bootParts)
        if (isNew(u"boot:"_s + b.partNumber))
            fresh.bootParts.push_back(b);
    for (const IdentPart &p : seed.identParts)
        if (isNew(u"ident:"_s + QString::number(p.digit) + u'/' + p.partNumber))
            fresh.identParts.push_back(p);
    for (const CoaxPart &p : seed.coaxParts)
        if (isNew(u"coax:"_s + p.partNumber))
            fresh.coaxParts.push_back(p);
    for (const SplicePart &p : seed.spliceParts)
        if (isNew(u"splice:"_s + p.partNumber))
            fresh.spliceParts.push_back(p);
    Library onePin;
    for (const PinPart &p : seed.pinParts) {
        onePin.pinParts = {p};
        if (isNew(seedEntryKeys(onePin).front()))
            fresh.pinParts.push_back(p);
    }
    Library merged = mergeLibraries(library, fresh);
    // Splice covering: the adhesive-lined flag reaches the user's copy of a seed heat shrink
    // once, if they have not made the entry their own (still approximate).
    for (const Sleeving &s : seed.sleevings) {
        if (!s.adhesiveLined || !isNew(u"adhesiveLined:"_s + s.id))
            continue;
        for (Sleeving &mine : merged.sleevings)
            if (mine.id == s.id && mine.approximate)
                mine.adhesiveLined = true;
    }
    // A seed housing's accessories reach the user's copy of it once, unless they gave it their own.
    for (const ConnectorPart &c : seed.connectorParts) {
        if (c.accessories.empty() || !isNew(u"accessories:"_s + c.partNumber))
            continue;
        for (ConnectorPart &mine : merged.connectorParts) {
            if (mine.partNumber == c.partNumber && mine.accessories.empty())
                mine.accessories = c.accessories;
        }
    }
    // A seed contact's mm2 rating reaches the user's copy of it once, unless it has its own.
    for (const PinPart &p : seed.pinParts) {
        if (p.kind != PinPartKind::Terminal || (!p.wireMinMm2 && !p.wireMaxMm2)
            || !isNew(u"metricRating:"_s + p.partNumber))
            continue;
        for (PinPart &mine : merged.pinParts) {
            if (mine.kind == PinPartKind::Terminal && mine.partNumber == p.partNumber && !mine.wireMinMm2
                && !mine.wireMaxMm2) {
                mine.wireMinMm2 = p.wireMinMm2;
                mine.wireMaxMm2 = p.wireMaxMm2;
            }
        }
    }
    if (merged == library || saveUserLibrary(merged, nullptr)) {
        const QStringList all = seedEntryKeys(seed);
        setOffered(offered + QSet<QString>(all.begin(), all.end()));
        return merged;
    }
    return library; // not saved: try again next time
}

QString userLibraryPath()
{
    return portable::dataLocation() + QStringLiteral("/library.json");
}

Library defaultLibrary()
{
    QFile file(QStringLiteral(":/default-library/library.json"));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return io::deserializeLibrary(file.readAll(), nullptr).value_or(Library{});
}

namespace {

bool byMakerAndName(const Device &a, const Device &b)
{
    static const QCollator order = [] { // "PDM8" before "PDM32"
        QCollator c;
        c.setNumericMode(true);
        c.setCaseSensitivity(Qt::CaseInsensitive);
        return c;
    }();
    const int maker = order.compare(a.manufacturer, b.manufacturer);
    return maker != 0 ? maker < 0 : order.compare(a.name, b.name) < 0;
}

} // namespace

const std::vector<Device> &builtInDevices(QStringList *problems)
{
    static const auto loaded = [] {
        std::pair<std::vector<Device>, QStringList> result;
        const QDir folder(QStringLiteral(":/device-library"));
        for (const QString &name : folder.entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name)) {
            QFile file(folder.filePath(name));
            QString error;
            if (!file.open(QIODevice::ReadOnly))
                result.second << name + QStringLiteral(": ") + file.errorString();
            else if (auto device = readDevice(file.readAll(), &error))
                result.first.push_back(std::move(*device));
            else
                result.second << name + QStringLiteral(": ") + error;
        }
        std::stable_sort(result.first.begin(), result.first.end(), byMakerAndName);
        return result;
    }();
    if (problems)
        *problems = loaded.second;
    return loaded.first;
}

Library loadUserLibrary(QString *warning)
{
    QFile file(userLibraryPath());
    if (!file.exists()) {
        const Library seed = defaultLibrary();
        const QStringList all = seedEntryKeys(seed); // the seed has them all
        setOffered(QSet<QString>(all.begin(), all.end()));
        return seed;
    }
    QString error;
    if (!file.open(QIODevice::ReadOnly)) {
        error = file.errorString();
    } else if (auto library = io::deserializeLibrary(file.readAll(), &error)) {
        file.close();
        return withNewSeedEntries(*library, defaultLibrary());
    }
    if (warning)
        *warning = Tr::tr("Your parts library (%1) could not be read: %2. Using the default library for now; "
                      "the file was not changed.")
                       .arg(QDir::toNativeSeparators(userLibraryPath()), error);
    return defaultLibrary();
}

namespace {

constexpr auto kFoldersKey = "library/folders";
constexpr auto kWritableFolderKey = "library/writableFolder";

// "" = personal. The same order as the parts libraries: writable first, then personal, then the folders.
QStringList librariesInOrder()
{
    const QString writable = writableLibraryFolder();
    QStringList order{writable};
    if (!writable.isEmpty())
        order << QString();
    for (const QString &folder : libraryFolders()) {
        if (folder != writable)
            order << folder;
    }
    return order;
}

QString besideLibrary(const QString &libraryFolder, const QString &name)
{
    const QString base =
        libraryFolder.isEmpty() ? QFileInfo(userLibraryPath()).absolutePath() : QDir::cleanPath(libraryFolder);
    return QDir(base).filePath(name);
}

bool saveLibraryTo(const QString &path, const Library &library, QString *error);

} // namespace

QStringList libraryFolders()
{
    QStringList folders;
    for (const QString &folder : QSettings().value(QLatin1StringView(kFoldersKey)).toStringList()) {
        const QString clean = QDir::cleanPath(folder.trimmed());
        if (!folder.trimmed().isEmpty() && !folders.contains(clean))
            folders << clean;
    }
    return folders;
}

void setLibraryFolders(const QStringList &folders)
{
    QStringList clean;
    for (const QString &folder : folders) {
        const QString path = QDir::cleanPath(folder.trimmed());
        if (!folder.trimmed().isEmpty() && !clean.contains(path))
            clean << path;
    }
    QSettings().setValue(QLatin1StringView(kFoldersKey), clean);
}

QString writableLibraryFolder()
{
    const QString folder = QDir::cleanPath(QSettings().value(QLatin1StringView(kWritableFolderKey)).toString());
    return libraryFolders().contains(folder) ? folder : QString();
}

void setWritableLibraryFolder(const QString &folder)
{
    QSettings().setValue(QLatin1StringView(kWritableFolderKey), folder.isEmpty() ? QString() : QDir::cleanPath(folder));
}

QString libraryFilePath(const QString &folder)
{
    return folder.isEmpty() ? userLibraryPath() : QDir(folder).filePath(QStringLiteral("library.json"));
}

LoadedLibraries loadLibraries()
{
    LoadedLibraries loaded;
    loaded.writableFolder = writableLibraryFolder();
    // The writable library first, then the personal one, then the other folders in order.
    QStringList order{loaded.writableFolder};
    if (!loaded.writableFolder.isEmpty())
        order << QString();
    for (const QString &folder : libraryFolders()) {
        if (folder != loaded.writableFolder)
            order << folder;
    }
    for (const QString &folder : order) {
        Library library;
        if (folder.isEmpty()) {
            QString warning;
            library = loadUserLibrary(&warning);
            if (!warning.isEmpty())
                loaded.warnings << warning;
        } else {
            QFile file(libraryFilePath(folder));
            QString error;
            if (folder == loaded.writableFolder && !QFileInfo(folder).isDir()) {
                // Not an empty library: saving one later would write over the shared file.
                loaded.warnings << Tr::tr("The parts library folder %1 was not found (is the drive connected?). "
                                          "Until it is back and File > Reload Parts Libraries is used, your edits "
                                          "are saved to your own library.")
                                       .arg(QDir::toNativeSeparators(folder));
                loaded.writableFolder = QString();
                continue;
            }
            if (!file.exists()) {
                if (folder != loaded.writableFolder) { // a new writable folder starts empty
                    loaded.warnings << Tr::tr("Parts library folder %1 has no library.json; it was skipped.")
                                           .arg(QDir::toNativeSeparators(folder));
                    continue;
                }
            } else if (!file.open(QIODevice::ReadOnly)) {
                error = file.errorString();
            } else if (auto read = io::deserializeLibrary(file.readAll(), &error)) {
                library = *read;
            }
            if (!error.isEmpty()) {
                loaded.warnings << Tr::tr("The parts library in %1 could not be read: %2. It was skipped.")
                                       .arg(QDir::toNativeSeparators(folder), error);
                if (folder == loaded.writableFolder)
                    loaded.writableFolder = QString(); // never overwrite a file that could not be read
                continue;
            }
        }
        if (folder == loaded.writableFolder)
            loaded.writable = library;
        loaded.sources.emplace_back(folder, library);
    }
    if (loaded.writableFolder.isEmpty()) {
        for (const auto &[folder, library] : loaded.sources) {
            if (folder.isEmpty())
                loaded.writable = library;
        }
    }
    loaded.writableRead = loaded.writable;
    for (const auto &[folder, library] : loaded.sources)
        loaded.merged = mergeLibraries(loaded.merged, library);
    return loaded;
}

bool saveWritableLibrary(const QString &folder, const Library &library, QString *error)
{
    return folder.isEmpty() ? saveUserLibrary(library, error) : saveLibraryTo(libraryFilePath(folder), library, error);
}

bool saveLibraryEdits(const LoadedLibraries &loaded, const Library &edited, QString *error)
{
    const QString &folder = loaded.writableFolder;
    const bool shared = !folder.isEmpty();
    auto refuse = [&](const QString &why) {
        if (error)
            *error = Tr::tr("Your parts library edits were not saved to %1: %2. They are kept until the program "
                            "closes; open Edit > Parts Library and press Save to try again.")
                         .arg(QDir::toNativeSeparators(folder), why);
        return false;
    };
    if (shared && !QFileInfo(folder).isDir())
        return refuse(Tr::tr("the folder was not found (is the drive connected?)"));
    QFile file(libraryFilePath(folder));
    std::optional<Library> onDisk;
    if (!file.exists()) {
        if (shared && !loaded.writableRead.isEmpty())
            return refuse(Tr::tr("its library.json is no longer there"));
    } else {
        QString readError;
        if (!file.open(QIODevice::ReadOnly))
            readError = file.errorString();
        else
            onDisk = io::deserializeLibrary(file.readAll(), &readError);
        file.close();
        if (!onDisk && shared)
            return refuse(Tr::tr("its library.json could not be read (%1)").arg(readError));
    }
    return saveWritableLibrary(folder,
                               onDisk && !(*onDisk == loaded.writableRead)
                                   ? applyLibraryEdits(loaded.writableRead, edited, *onDisk)
                                   : edited,
                               error);
}

namespace {

bool saveLibraryTo(const QString &path, const Library &library, QString *error)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    const QByteArray data = io::serializeLibrary(library);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
        if (error)
            *error = Tr::tr("Could not save the parts library to %1: %2")
                         .arg(QDir::toNativeSeparators(path), file.errorString());
        return false;
    }
    return true;
}

} // namespace

QString assemblyFolder(const QString &libraryFolder)
{
    return besideLibrary(libraryFolder, QStringLiteral("assemblies"));
}

QString assemblyPath(const QString &libraryFolder, const QString &name)
{
    QString file = name.trimmed();
    for (QChar &c : file) {
        if (QStringView(u"/\\:*?\"<>|").contains(c) || c.unicode() < 32)
            c = u'_';
    }
    if (file.isEmpty() || file.startsWith(u'.'))
        file.prepend(u'_');
    // Names Windows can't use for a file, kept out on every platform so a shared folder works
    // the same everywhere: device names (CON, PRN, AUX, NUL, COM1-9, LPT1-9) in any case, also
    // before an extension ("nul.x"), and a name ending in a dot or space.
    static const QRegularExpression reserved(QStringLiteral("^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(\\..*)?$"),
                                             QRegularExpression::CaseInsensitiveOption);
    if (reserved.match(file).hasMatch())
        file.prepend(u'_');
    if (file.endsWith(u'.') || file.endsWith(u' '))
        file.append(u'_');
    return QDir(assemblyFolder(libraryFolder)).filePath(file + QStringLiteral(".tbh"));
}

std::vector<AssemblyFile> listAssemblies(QStringList *warnings)
{
    std::vector<AssemblyFile> assemblies;
    QSet<QString> names;
    for (const QString &library : librariesInOrder()) {
        const QDir dir(assemblyFolder(library));
        for (const QFileInfo &file :
             dir.entryInfoList({QStringLiteral("*.tbh")}, QDir::Files | QDir::Readable, QDir::Name | QDir::IgnoreCase)) {
            QString error;
            const auto harness = io::readTbhFile(file.absoluteFilePath(), &error);
            if (!harness) {
                if (warnings)
                    *warnings << Tr::tr("The assembly %1 could not be read: %2")
                                     .arg(QDir::toNativeSeparators(file.absoluteFilePath()), error);
                continue;
            }
            const QString name = harness->info.name.trimmed().isEmpty() ? file.completeBaseName() : harness->info.name.trimmed();
            if (names.contains(name.toCaseFolded()))
                continue;
            names.insert(name.toCaseFolded());
            assemblies.push_back({name, harness->info.description, file.absoluteFilePath(), library,
                                  assemblyContents(*harness),
                                  harness->info.premade == PremadeKind::None ? QString() : harness->info.partNumber});
        }
    }
    return assemblies;
}

bool saveAssembly(const QString &libraryFolder, const Harness &assembly, QString *error)
{
    const QString path = assemblyPath(libraryFolder, assembly.info.name);
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        if (error)
            *error = Tr::tr("Could not create the folder %1.").arg(QDir::toNativeSeparators(QFileInfo(path).absolutePath()));
        return false;
    }
    return io::writeTbhFile(path, assembly, error);
}

QString devicePath(const QString &libraryFolder, const QString &deviceId)
{
    // Through deviceIdFor(), so an id in a file from someone else can't name another folder.
    return QDir(besideLibrary(libraryFolder, QStringLiteral("devices"))).filePath(deviceIdFor(deviceId) + QStringLiteral(".json"));
}

std::optional<Device> readDeviceFile(const QString &path, QString *error)
{
    constexpr qint64 kLargest = 32 * 1024 * 1024; // with photos; anything more is not a device
    QFile file(path);
    QString problem;
    std::optional<Device> device;
    if (!file.open(QIODevice::ReadOnly))
        problem = file.errorString();
    else if (file.size() > kLargest)
        problem = Tr::tr("the file is too large for a device");
    else
        device = readDevice(file.readAll(), &problem);
    if (!device && error)
        *error = Tr::tr("The device file %1 could not be read: %2").arg(QDir::toNativeSeparators(path), problem);
    return device;
}

bool writeDeviceFile(const QString &path, const Device &device, QString *error)
{
    QSaveFile file(path);
    const QByteArray data = writeDevice(device);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
        if (error)
            *error = Tr::tr("Could not save the device to %1: %2").arg(QDir::toNativeSeparators(path), file.errorString());
        return false;
    }
    return true;
}

bool saveDevice(const QString &libraryFolder, const Device &device, QString *error)
{
    const QString path = devicePath(libraryFolder, device.id);
    const QString folder = QFileInfo(path).absolutePath();
    if (!QDir().mkpath(folder)) {
        if (error)
            *error = Tr::tr("Could not create the folder %1.").arg(QDir::toNativeSeparators(folder));
        return false;
    }
    return writeDeviceFile(path, device, error);
}

std::vector<DeviceFile> listDevices(QStringList *warnings)
{
    std::vector<DeviceFile> devices;
    QSet<QString> ids;
    for (const QString &library : librariesInOrder()) {
        const QDir dir(besideLibrary(library, QStringLiteral("devices")));
        for (const QFileInfo &file :
             dir.entryInfoList({QStringLiteral("*.json")}, QDir::Files | QDir::Readable, QDir::Name | QDir::IgnoreCase)) {
            QString error;
            auto device = readDeviceFile(file.absoluteFilePath(), &error);
            if (!device) {
                if (warnings)
                    *warnings << error;
                continue;
            }
            if (ids.contains(deviceIdFor(device->id)))
                continue;
            ids.insert(deviceIdFor(device->id));
            devices.push_back({std::move(*device), file.absoluteFilePath(), library});
        }
    }
    for (const Device &device : builtInDevices())
        if (!ids.contains(device.id))
            devices.push_back({device, {}, {}});
    std::stable_sort(devices.begin(), devices.end(),
                     [](const DeviceFile &a, const DeviceFile &b) { return byMakerAndName(a.device, b.device); });
    return devices;
}

bool saveUserLibrary(const Library &library, QString *error)
{
    const QString path = userLibraryPath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    const QByteArray data = io::serializeLibrary(library);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
        if (error)
            *error = Tr::tr("Could not save the parts library to %1: %2")
                         .arg(QDir::toNativeSeparators(path), file.errorString());
        return false;
    }
    return true;
}

} // namespace tbh::app::libraryStore
