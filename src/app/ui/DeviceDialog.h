// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// #31: picks a device, built in or the user's own, and which of its plugs to add, with their pins,
// pin layout and where the pinout comes from shown first. Device files are imported, saved and
// deleted here; SaveDeviceDialog makes one from connectors drawn on the schematic.

#include "LibraryStore.h"
#include "model/DeviceLibrary.h"

#include <QDialog>

class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;
class QTreeWidget;

namespace tbh::app {

class PictureView;

class DeviceDialog : public QDialog
{
    Q_OBJECT

public:
    // Lists libraryStore::listDevices(). Files are imported to, and deleted from, the library of
    // `writableFolder` ("" = personal) only.
    explicit DeviceDialog(const QString &writableFolder, QWidget *parent = nullptr);

    const Device *device() const; // nullptr: none picked
    std::vector<size_t> plugs() const;
    QString firmware() const; // "" = the pinout as first published

    // Reads the devices again and shows the one with this id.
    void reload(const QString &deviceId = {});
    // Copies device files into the library, asking before one is replaced. Says what was wrong.
    void importFiles(const QStringList &paths);

private:
    const libraryStore::DeviceFile *current() const;
    void chooseImport();
    void saveToFile();
    void deleteDevice();
    void fillTree();
    void showDevice();
    void showPlug();
    void updateAdd();

    QString m_writableFolder;
    std::vector<libraryStore::DeviceFile> m_devices;
    QLineEdit *m_search;
    QComboBox *m_kind;
    QTreeWidget *m_tree;
    QLabel *m_title;
    QLabel *m_about;
    QLabel *m_firmwareLabel;
    QComboBox *m_firmware;
    QListWidget *m_plugs;
    PictureView *m_face;
    QLabel *m_faceSource;
    QTableWidget *m_pins;
    QPushButton *m_add;
    QPushButton *m_delete;
    QPushButton *m_save;
    QLabel *m_problems;
};

// What to call the device made of `connectors`, and where its pinout comes from; or which device they
// are a new version of.
class SaveDeviceDialog : public QDialog
{
    Q_OBJECT

public:
    // `existing`: the devices that can be updated (updatableDevices()). It always starts as a new
    // device, so that none is replaced without the user picking it.
    SaveDeviceDialog(const QString &libraryName, std::vector<Connector> connectors,
                     std::vector<libraryStore::DeviceFile> existing = {}, QWidget *parent = nullptr);

    Device device() const;

private:
    const Device *updated() const; // the one to update; nullptr = a new device
    void showTarget();

    std::vector<Connector> m_connectors;
    std::vector<libraryStore::DeviceFile> m_existing;
    QComboBox *m_target;
    QLabel *m_changes; // which plugs are replaced, added and kept
    QPushButton *m_save = nullptr;
    QLineEdit *m_maker;
    QLineEdit *m_name;
    QLineEdit *m_shortName;
    QComboBox *m_kind;
    QComboBox *m_group;
    QLineEdit *m_sourceTitle;
    QLineEdit *m_sourceUrl;
    QPlainTextEdit *m_notes;
};

// Why these connectors can't be saved as a device, or "".
QString deviceProblem(const std::vector<Connector> &connectors);
// The devices that saving these connectors can update: those in the library of `folder`, and built-in
// ones the connectors were added from (one of the user's own then takes its place).
std::vector<libraryStore::DeviceFile> updatableDevices(const QString &folder, const std::vector<Connector> &connectors);
// Saves `device` in the library of `folder`, asking first if that replaces another or takes the
// place of a built-in one. False if it was not saved; errors are shown.
bool saveDeviceAsking(QWidget *parent, const QString &folder, const Device &device);

} // namespace tbh::app
