// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/DeviceDialog.h"

#include "ui/FileFolders.h"
#include "ui/PictureField.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTableWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace tbh::app {

namespace {
constexpr int kDeviceRole = Qt::UserRole; // index in m_devices; makers have none
constexpr int kAllKinds = -1, kOwn = -2;  // in the kind list, beside the DeviceKinds
constexpr int kFirstGroup = 100;          // and the DeviceGroups, from here up
constexpr DeviceGroup kGroups[] = {DeviceGroup::AftermarketEcu, DeviceGroup::AftermarketDevice, DeviceGroup::FactoryEcu,
                                   DeviceGroup::FactoryDevice};
constexpr DeviceKind kKinds[] = {DeviceKind::EngineEcu, DeviceKind::TransmissionController, DeviceKind::Power,
                                 DeviceKind::Can,       DeviceKind::Dash,                   DeviceKind::Sensor,
                                 DeviceKind::Other};
} // namespace

DeviceDialog::DeviceDialog(const QString &writableFolder, QWidget *parent)
    : QDialog(parent)
    , m_writableFolder(writableFolder)
    , m_search(new QLineEdit(this))
    , m_kind(new QComboBox(this))
    , m_tree(new QTreeWidget(this))
    , m_title(new QLabel(this))
    , m_about(new QLabel(this))
    , m_firmwareLabel(new QLabel(tr("&Firmware:"), this))
    , m_firmware(new QComboBox(this))
    , m_plugs(new QListWidget(this))
    , m_face(new PictureView(this))
    , m_faceSource(new QLabel(this))
    , m_pins(new QTableWidget(0, 3, this))
    , m_add(nullptr)
    , m_delete(nullptr)
    , m_save(nullptr)
    , m_problems(new QLabel(this))
{
    setWindowTitle(tr("Connector Library"));

    m_search->setPlaceholderText(tr("Search maker, device or part number"));
    m_search->setClearButtonEnabled(true);
    m_search->setAccessibleName(tr("Search devices"));
    m_kind->setAccessibleName(tr("Kind of device"));
    m_tree->setHeaderHidden(true);
    m_tree->setAccessibleName(tr("Devices"));
    m_tree->setExpandsOnDoubleClick(false); // a click on the name does it

    m_title->setTextFormat(Qt::PlainText);
    QFont bold = m_title->font();
    bold.setBold(true);
    bold.setPointSizeF(bold.pointSizeF() * 1.2);
    m_title->setFont(bold);
    m_about->setWordWrap(true);
    m_about->setTextFormat(Qt::RichText);
    m_about->setTextInteractionFlags(Qt::TextBrowserInteraction);
    m_about->setOpenExternalLinks(true); // in the user's browser, only when clicked
    m_firmwareLabel->setBuddy(m_firmware);
    m_firmware->setToolTip(tr("Later firmware of this device gives some of its pins another function"));
    m_plugs->setAccessibleName(tr("Connectors to add"));
    m_plugs->setToolTip(tr("Tick the connectors to add. Select one to see its pins."));
    m_face->setAccessibleName(tr("Pin layout"));
    m_faceSource->setWordWrap(true);
    m_faceSource->setTextFormat(Qt::PlainText);
    m_pins->setHorizontalHeaderLabels({tr("Pin"), tr("Circuit"), tr("Maker's loom")});
    m_pins->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_pins->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_pins->verticalHeader()->hide();
    m_pins->verticalHeader()->setDefaultSectionSize(22);
    m_pins->horizontalHeader()->setStretchLastSection(true);
    m_pins->setAccessibleName(tr("Pins"));

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    m_add = buttons->addButton(tr("&Add to Sheet"), QDialogButtonBox::AcceptRole);
    m_add->setDefault(true);
    auto *import = new QPushButton(tr("&Import..."), this);
    import->setToolTip(tr("Add device files someone gave you to your library"));
    m_save = new QPushButton(tr("&Save to File..."), this);
    m_save->setToolTip(tr("Save this device as a file to give to someone"));
    m_delete = new QPushButton(tr("&Delete..."), this);
    for (QPushButton *button : {import, m_save, m_delete})
        button->setAutoDefault(false);
    m_problems->setWordWrap(true);
    m_problems->setTextFormat(Qt::PlainText);
    connect(import, &QPushButton::clicked, this, &DeviceDialog::chooseImport);
    connect(m_save, &QPushButton::clicked, this, &DeviceDialog::saveToFile);
    connect(m_delete, &QPushButton::clicked, this, &DeviceDialog::deleteDevice);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_search, &QLineEdit::textChanged, this, &DeviceDialog::fillTree);
    connect(m_kind, &QComboBox::currentIndexChanged, this, &DeviceDialog::fillTree);
    connect(m_tree, &QTreeWidget::currentItemChanged, this, &DeviceDialog::showDevice);
    // A group or maker opens and closes by its name too (a click on its arrow does not get here).
    connect(m_tree, &QTreeWidget::itemClicked, this, [](QTreeWidgetItem *item) {
        if (item->childCount() > 0)
            item->setExpanded(!item->isExpanded());
    });
    connect(m_plugs, &QListWidget::currentRowChanged, this, &DeviceDialog::showPlug);
    connect(m_plugs, &QListWidget::itemChanged, this, &DeviceDialog::updateAdd);
    connect(m_firmware, &QComboBox::currentIndexChanged, this, &DeviceDialog::showPlug);

    auto *list = new QWidget(this);
    auto *listLayout = new QVBoxLayout(list);
    listLayout->setContentsMargins(0, 0, 0, 0);
    listLayout->addWidget(m_search);
    listLayout->addWidget(m_kind);
    listLayout->addWidget(m_tree, 1);

    auto *firmwareRow = new QHBoxLayout;
    firmwareRow->addWidget(m_firmwareLabel);
    firmwareRow->addWidget(m_firmware, 1);
    auto *plugColumn = new QVBoxLayout;
    plugColumn->addWidget(m_plugs, 2);
    plugColumn->addWidget(m_face, 3);
    plugColumn->addWidget(m_faceSource);
    auto *plugRow = new QHBoxLayout;
    plugRow->addLayout(plugColumn, 1);
    plugRow->addWidget(m_pins, 1);
    auto *details = new QWidget(this);
    auto *detailsLayout = new QVBoxLayout(details);
    detailsLayout->setContentsMargins(0, 0, 0, 0);
    detailsLayout->addWidget(m_title);
    detailsLayout->addWidget(m_about);
    detailsLayout->addLayout(firmwareRow);
    detailsLayout->addLayout(plugRow, 1);

    auto *splitter = new QSplitter(this);
    splitter->addWidget(list);
    splitter->addWidget(details);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({260, 700});
    splitter->setChildrenCollapsible(false);
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(splitter, 1);
    layout->addWidget(m_problems);
    auto *bottom = new QHBoxLayout;
    bottom->addWidget(import);
    bottom->addWidget(m_save);
    bottom->addWidget(m_delete);
    bottom->addStretch();
    bottom->addWidget(buttons);
    layout->addLayout(bottom);
    resize(980, 660);

    reload();
    m_search->setFocus();
}

void DeviceDialog::reload(const QString &deviceId)
{
    QStringList warnings;
    std::vector<libraryStore::DeviceFile> devices = libraryStore::listDevices(&warnings);
    m_problems->setText(warnings.join(u'\n'));
    m_problems->setVisible(!warnings.isEmpty());
    {
        const QSignalBlocker treeBlocker(m_tree), kindBlocker(m_kind);
        m_tree->clear(); // its items are indexes into the old list
        m_devices = std::move(devices);
        const QVariant kind = m_kind->currentData();
        m_kind->clear();
        m_kind->addItem(tr("All devices"), kAllKinds);
        if (std::any_of(m_devices.begin(), m_devices.end(), [](const auto &d) { return !d.path.isEmpty(); }))
            m_kind->addItem(tr("Added by you or your team"), kOwn);
        for (const DeviceGroup g : kGroups)
            if (std::any_of(m_devices.begin(), m_devices.end(), [&](const auto &d) { return d.device.group == g; }))
                m_kind->addItem(deviceGroupName(g), kFirstGroup + int(g));
        m_kind->insertSeparator(m_kind->count());
        for (const DeviceKind k : kKinds)
            if (std::any_of(m_devices.begin(), m_devices.end(), [&](const auto &d) { return d.device.kind == k; }))
                m_kind->addItem(deviceKindName(k), int(k));
        // Nothing was chosen yet when the dialog opens; the separator has no data either.
        m_kind->setCurrentIndex(kind.isValid() ? std::max(0, m_kind->findData(kind)) : 0);
    }
    fillTree();
    if (deviceId.isEmpty())
        return;
    for (QTreeWidgetItemIterator it(m_tree); *it; ++it) {
        const QVariant index = (*it)->data(0, kDeviceRole);
        if (index.isValid() && m_devices[size_t(index.toInt())].device.id == deviceId)
            m_tree->setCurrentItem(*it);
    }
}

void DeviceDialog::chooseImport()
{
    const QStringList paths = QFileDialog::getOpenFileNames(this, tr("Import Devices"), fileFolders::deviceFolder(),
                                                            tr("Device files (*.json)"));
    if (paths.isEmpty())
        return;
    fileFolders::rememberDevice(paths.front());
    importFiles(paths);
}

void DeviceDialog::importFiles(const QStringList &paths)
{
    QStringList problems;
    QString last;
    for (const QString &path : paths) {
        QString error;
        const std::optional<Device> device = libraryStore::readDeviceFile(path, &error);
        if (!device)
            problems << error;
        else if (saveDeviceAsking(this, m_writableFolder, *device))
            last = device->id;
    }
    if (!last.isEmpty()) {
        m_search->clear(); // or a filter could hide what was just added
        m_kind->setCurrentIndex(0);
        reload(last);
    }
    if (!problems.isEmpty())
        QMessageBox::warning(this, tr("Import Devices"), problems.join(u"\n\n"_s));
}

void DeviceDialog::saveToFile()
{
    const Device *d = device();
    if (!d)
        return;
    QString path = QFileDialog::getSaveFileName(
        this, tr("Save Device to File"), QDir(fileFolders::deviceFolder()).filePath(deviceIdFor(d->id) + u".json"_s),
        tr("Device files (*.json)"));
    if (path.isEmpty())
        return;
    QString error;
    if (!libraryStore::writeDeviceFile(path, *d, &error))
        QMessageBox::warning(this, tr("Save Device to File"), error);
    else
        fileFolders::rememberDevice(path);
}

void DeviceDialog::deleteDevice()
{
    const libraryStore::DeviceFile *d = current();
    if (!d || d->path.isEmpty() || d->libraryFolder != m_writableFolder)
        return;
    if (QMessageBox::question(this, tr("Delete Device"),
                              tr("Delete %1 from your library? Connectors already in a drawing stay as they are. "
                                 "This can't be undone.")
                                  .arg(d->device.fullName()))
        != QMessageBox::Yes)
        return;
    QFile file(d->path);
    if (!file.remove())
        QMessageBox::warning(this, tr("Delete Device"),
                             tr("Could not delete %1: %2").arg(QDir::toNativeSeparators(d->path), file.errorString()));
    reload();
}

const Device *DeviceDialog::device() const
{
    const libraryStore::DeviceFile *d = current();
    return d ? &d->device : nullptr;
}

const libraryStore::DeviceFile *DeviceDialog::current() const
{
    const QTreeWidgetItem *item = m_tree->currentItem();
    const QVariant index = item ? item->data(0, kDeviceRole) : QVariant();
    return index.isValid() ? &m_devices[size_t(index.toInt())] : nullptr;
}

std::vector<size_t> DeviceDialog::plugs() const
{
    std::vector<size_t> plugs;
    for (int row = 0; row < m_plugs->count(); ++row)
        if (m_plugs->item(row)->checkState() == Qt::Checked)
            plugs.push_back(size_t(row));
    return plugs;
}

QString DeviceDialog::firmware() const
{
    return m_firmware->currentData().toString();
}

void DeviceDialog::fillTree()
{
    const Device *before = device(); // m_devices only changes in reload(), which empties the tree first
    const int kind = m_kind->currentData().toInt();
    QTreeWidgetItem *current = nullptr;
    QTreeWidgetItem *first = nullptr;
    {
        const QSignalBlocker blocker(m_tree);
        m_tree->clear();
        QFont bold = m_tree->font();
        bold.setBold(true);
        for (const DeviceGroup g : kGroups) {
            QTreeWidgetItem *group = nullptr;
            QTreeWidgetItem *maker = nullptr;
            for (size_t i = 0; i < m_devices.size(); ++i) {
                const Device &d = m_devices[i].device;
                const bool own = !m_devices[i].path.isEmpty();
                const bool wanted = kind == kAllKinds      ? true
                                    : kind == kOwn         ? own
                                    : kind >= kFirstGroup ? int(g) == kind - kFirstGroup
                                                           : int(d.kind) == kind;
                if (d.group != g || !wanted || !deviceMatches(d, m_search->text()))
                    continue;
                if (!group) {
                    group = new QTreeWidgetItem(m_tree, {deviceGroupName(g)});
                    group->setFlags(Qt::ItemIsEnabled);
                    group->setFont(0, bold);
                }
                if (!maker || maker->text(0) != d.manufacturer) {
                    maker = new QTreeWidgetItem(group, {d.manufacturer});
                    maker->setFlags(Qt::ItemIsEnabled);
                }
                auto *item = new QTreeWidgetItem(maker, {d.name});
                item->setData(0, kDeviceRole, int(i));
                item->setToolTip(0, own ? tr("%1, added by you or your team").arg(deviceKindName(d.kind))
                                        : deviceKindName(d.kind));
                if (!first)
                    first = item;
                if (&d == before)
                    current = item;
            }
        }
        // All of them is a long list: only the makers, until there is something to look for.
        if (m_search->text().trimmed().isEmpty() && kind == kAllKinds)
            m_tree->expandToDepth(0);
        else
            m_tree->expandAll();
        m_tree->setCurrentItem(current ? current : first);
    }
    if (device() != before || !before)
        showDevice();
}

void DeviceDialog::showDevice()
{
    const Device *d = device();
    {
        const QSignalBlocker plugBlocker(m_plugs), firmwareBlocker(m_firmware);
        m_plugs->clear();
        m_firmware->clear();
        m_firmware->addItem(tr("As in the pinout above"), QString());
        if (d) {
            for (const DevicePlug &plug : d->plugs) {
                QString text = plug.label;
                if (!plug.description.isEmpty())
                    text += u" — "_s + plug.description;
                if (!plug.partNumber.isEmpty())
                    text += u" — "_s + plug.partNumber;
                auto *item = new QListWidgetItem(text, m_plugs);
                item->setToolTip(text);
                item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
                item->setCheckState(Qt::Checked);
            }
            for (const DeviceFirmware &f : d->firmware)
                m_firmware->addItem(tr("%1 or later").arg(f.name), f.name);
            m_plugs->setCurrentRow(0);
        }
    }
    m_firmwareLabel->setVisible(d && !d->firmware.empty());
    m_firmware->setVisible(d && !d->firmware.empty());
    m_title->setText(d ? d->fullName()
                       : m_tree->currentItem() ? tr("Pick a device in the list")
                                               : tr("No device matches the search"));
    QStringList about;
    if (d) {
        const QString title = d->sourceTitle.toHtmlEscaped();
        if (!title.isEmpty())
            about << tr("Pinout from: %1")
                         .arg(d->sourceUrl.isEmpty()
                                  ? title
                                  : u"<a href=\"%1\">%2</a>"_s.arg(d->sourceUrl.toHtmlEscaped(), title));
        if (const auto *file = current(); !file->path.isEmpty())
            about << (file->libraryFolder.isEmpty()
                          ? tr("Added to your library. To change it, add it to a sheet, edit it there and use Edit > "
                               "Add Selection to Connector Library.")
                          : tr("From the library in %1").arg(QDir::toNativeSeparators(file->libraryFolder)))
                         .toHtmlEscaped();
        if (!d->notes.isEmpty())
            about << d->notes.toHtmlEscaped();
        about << u"<b>%1</b>"_s.arg(
            tr("Not verified: check it against the maker's latest pinout before wiring.").toHtmlEscaped());
    }
    m_about->setText(about.join(u"<br>"_s));
    const auto *file = current();
    const bool own = file && !file->path.isEmpty();
    m_save->setEnabled(file);
    m_delete->setEnabled(own && file->libraryFolder == m_writableFolder);
    m_delete->setToolTip(m_delete->isEnabled() ? tr("Delete this device from your library")
                         : own                 ? tr("This device is in a library your edits do not go to")
                                               : tr("Built-in devices can't be deleted"));
    showPlug();
    updateAdd();
}

void DeviceDialog::showPlug()
{
    const Device *d = device();
    const int row = m_plugs->currentRow();
    m_pins->setRowCount(0);
    const bool any = d && row >= 0 && row < int(d->plugs.size());
    const PlugFace *face = any && d->plugs[size_t(row)].face ? &*d->plugs[size_t(row)].face : nullptr;
    m_face->setVisible(m_face->setPicture(face ? plugFaceSvg(*face) : any ? d->plugs[size_t(row)].picture : QByteArray()));
    const bool picture = any && !face && !d->plugs[size_t(row)].picture.isEmpty();
    m_faceSource->setText(!any || picture                 ? QString()
                          : face && !face->source.isEmpty() ? tr("Pin layout from: %1").arg(face->source)
                          : face                            ? QString()
                                                            : tr("No pin layout drawing for this connector."));
    if (!any)
        return;
    const std::vector<DevicePin> pins = devicePins(*d, size_t(row), firmware());
    m_pins->setRowCount(int(pins.size()));
    for (int r = 0; r < int(pins.size()); ++r) {
        const DevicePin &pin = pins[size_t(r)];
        const QString texts[] = {pin.label, pin.circuit, pin.color};
        for (int c = 0; c < 3; ++c) {
            auto *item = new QTableWidgetItem(texts[c]);
            item->setToolTip(texts[c]);
            m_pins->setItem(r, c, item);
        }
    }
    m_pins->resizeColumnToContents(0);
    m_pins->setColumnWidth(1, 190);
    m_pins->setColumnHidden(2, std::all_of(pins.begin(), pins.end(), [](const DevicePin &p) { return p.color.isEmpty(); }));
}

void DeviceDialog::updateAdd()
{
    m_add->setEnabled(device() && !plugs().empty());
}

SaveDeviceDialog::SaveDeviceDialog(const QString &libraryName, std::vector<Connector> connectors,
                                   std::vector<libraryStore::DeviceFile> existing, QWidget *parent)
    : QDialog(parent)
    , m_connectors(std::move(connectors))
    , m_existing(std::move(existing))
    , m_target(new QComboBox(this))
    , m_changes(new QLabel(this))
    , m_maker(new QLineEdit(this))
    , m_name(new QLineEdit(this))
    , m_shortName(new QLineEdit(this))
    , m_kind(new QComboBox(this))
    , m_group(new QComboBox(this))
    , m_sourceTitle(new QLineEdit(this))
    , m_sourceUrl(new QLineEdit(this))
    , m_notes(new QPlainTextEdit(this))
{
    setWindowTitle(tr("Add to Connector Library"));
    QStringList labels;
    for (const Connector &c : m_connectors)
        labels << c.label;
    auto *intro = new QLabel(tr("Adds %1 to the Connector Library, ready for the next harness. Pin "
                                "names, circuits, part numbers and pictures are kept; wires, terminals and seals are not "
                                "(Save as Assembly keeps those). It is saved in %2.")
                                 .arg(labels.join(u", "_s), libraryName),
                             this);
    intro->setWordWrap(true);
    intro->setTextFormat(Qt::PlainText);
    m_maker->setPlaceholderText(tr("e.g. Haltech"));
    m_name->setPlaceholderText(tr("e.g. Nexus R5"));
    m_shortName->setPlaceholderText(tr("Optional, for the connectors' labels"));
    for (const DeviceKind kind : kKinds)
        m_kind->addItem(deviceKindName(kind), int(kind));
    for (const DeviceGroup group : kGroups)
        m_group->addItem(deviceGroupName(group), int(group));
    // Blank until picked, so that a sensor does not end up with the ECUs unnoticed.
    for (QComboBox *box : {m_kind, m_group}) {
        box->setPlaceholderText(tr("Pick one"));
        box->setCurrentIndex(-1);
    }
    m_sourceTitle->setPlaceholderText(tr("Optional, e.g. Installation manual, page 12"));
    m_sourceUrl->setPlaceholderText(tr("Optional, https://..."));
    m_notes->setPlaceholderText(tr("Optional, anything to know before wiring"));
    m_notes->setTabChangesFocus(true);
    m_notes->setFixedHeight(QFontMetrics(m_notes->font()).lineSpacing() * 3 + 12);
    m_target->setObjectName(u"deviceTarget"_s);
    m_target->addItem(tr("A new device"), -1);
    int start = 0;
    for (size_t i = 0; i < m_existing.size(); ++i) {
        const auto &[device, path, folder] = m_existing[i];
        m_target->addItem(path.isEmpty() ? tr("Update %1 (built in)").arg(device.fullName())
                                         : tr("Update %1").arg(device.fullName()),
                          int(i));
        if (start == 0 && !path.isEmpty() && isFromDevice(m_connectors, device))
            start = m_target->count() - 1;
    }
    m_target->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon); // names can be long
    m_changes->setWordWrap(true);
    m_changes->setTextFormat(Qt::PlainText);
    auto *form = new QFormLayout;
    form->addRow(tr("Save &as:"), m_target);
    form->addRow(m_changes);
    form->setRowVisible(m_target, !m_existing.empty());
    form->addRow(tr("&Maker:"), m_maker);
    form->addRow(tr("&Device:"), m_name);
    form->addRow(tr("S&hort name:"), m_shortName);
    form->addRow(tr("&Kind:"), m_kind);
    form->addRow(tr("&Group:"), m_group);
    form->addRow(tr("&Pinout from:"), m_sourceTitle);
    form->addRow(tr("&Link:"), m_sourceUrl);
    form->addRow(tr("&Notes:"), m_notes);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    m_save = buttons->button(QDialogButtonBox::Save);
    m_save->setEnabled(false);
    const auto updateSave = [this] {
        m_save->setEnabled(!m_maker->text().trimmed().isEmpty() && !m_name->text().trimmed().isEmpty()
                         && m_kind->currentIndex() >= 0 && m_group->currentIndex() >= 0);
    };
    for (QLineEdit *edit : {m_maker, m_name})
        connect(edit, &QLineEdit::textChanged, this, updateSave);
    for (QComboBox *box : {m_kind, m_group})
        connect(box, &QComboBox::currentIndexChanged, this, updateSave);
    connect(m_target, &QComboBox::currentIndexChanged, this, &SaveDeviceDialog::showTarget);
    m_target->setCurrentIndex(start);
    showTarget();
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(intro);
    layout->addLayout(form);
    layout->addWidget(buttons);
    resize(480, layout->hasHeightForWidth() ? layout->totalHeightForWidth(480) : sizeHint().height());
}

const Device *SaveDeviceDialog::updated() const
{
    const int index = m_target->currentData().toInt();
    return index < 0 ? nullptr : &m_existing[size_t(index)].device;
}

void SaveDeviceDialog::showTarget()
{
    const Device *d = updated();
    const Device blank;
    const Device &from = d ? *d : blank;
    m_maker->setText(from.manufacturer);
    m_name->setText(from.name);
    m_shortName->setText(from.shortName);
    m_kind->setCurrentIndex(d ? m_kind->findData(int(d->kind)) : -1);
    m_group->setCurrentIndex(d ? m_group->findData(int(d->group)) : -1);
    m_sourceTitle->setText(from.sourceTitle);
    m_sourceUrl->setText(from.sourceUrl);
    m_notes->setPlainText(from.notes);
    m_save->setText(d ? tr("&Update") : tr("&Save"));
    QStringList changes;
    if (d) {
        const DeviceUpdate update = updatedDevice(*d, m_connectors);
        if (!update.replaced.isEmpty())
            changes << tr("Replaced with the selection: %1.").arg(update.replaced.join(u", "_s));
        if (!update.added.isEmpty())
            changes << tr("Added to the device: %1.").arg(update.added.join(u", "_s));
        if (!update.kept.isEmpty())
            changes << tr("Stays as it is: %1.").arg(update.kept.join(u", "_s));
    }
    m_changes->setText(changes.join(u'\n'));
    m_changes->setVisible(d);
}

Device SaveDeviceDialog::device() const
{
    const Device *old = updated();
    Device d = old ? updatedDevice(*old, m_connectors).device : Device{};
    d.manufacturer = m_maker->text().trimmed();
    d.name = m_name->text().trimmed();
    d.shortName = m_shortName->text().trimmed();
    if (!old) // an update keeps its id, so a corrected name does not make a second one
        d.id = deviceIdFor(d.fullName());
    d.kind = DeviceKind(m_kind->currentData().toInt());
    d.group = DeviceGroup(m_group->currentData().toInt());
    d.sourceTitle = m_sourceTitle->text().trimmed();
    d.sourceUrl = m_sourceUrl->text().trimmed();
    d.notes = m_notes->toPlainText().trimmed();
    if (!old)
        for (const Connector &c : m_connectors)
            d.plugs.push_back(plugFromConnector(c, d.shortName.isEmpty() ? d.name : d.shortName));
    return d;
}

std::vector<libraryStore::DeviceFile> updatableDevices(const QString &folder, const std::vector<Connector> &connectors)
{
    std::vector<libraryStore::DeviceFile> devices = libraryStore::listDevices();
    std::erase_if(devices, [&](const libraryStore::DeviceFile &d) {
        return d.path.isEmpty() ? !isFromDevice(connectors, d.device) : d.libraryFolder != folder;
    });
    return devices;
}

QString deviceProblem(const std::vector<Connector> &connectors)
{
    if (connectors.empty())
        return DeviceDialog::tr("Select the connectors of the device on the schematic.");
    for (const Connector &c : connectors)
        if (std::any_of(c.pins.begin(), c.pins.end(), [](const Pin &p) { return p.sameContact; }))
            return DeviceDialog::tr("%1 has contacts with several lines, which a device can't hold yet. Use Save Selection as "
                                    "Assembly instead.")
                .arg(c.label);
    Device d;
    d.id = d.manufacturer = d.name = u"x"_s;
    for (const Connector &c : connectors)
        d.plugs.push_back(plugFromConnector(c, {}));
    QString error;
    return readDevice(writeDevice(d), &error) ? QString() : DeviceDialog::tr("This can't be saved as a device: %1.").arg(error);
}

bool saveDeviceAsking(QWidget *parent, const QString &folder, const Device &device)
{
    const QString title = DeviceDialog::tr("Save Device");
    QString error;
    const std::optional<Device> checked = readDevice(writeDevice(device), &error);
    if (!checked) {
        QMessageBox::warning(parent, title, DeviceDialog::tr("This can't be saved as a device: %1.").arg(error));
        return false;
    }
    const std::vector<Device> &builtIn = libraryStore::builtInDevices();
    QString question;
    if (const QString path = libraryStore::devicePath(folder, device.id); QFile::exists(path)) {
        const std::optional<Device> old = libraryStore::readDeviceFile(path, nullptr); // may be named differently
        question = DeviceDialog::tr("Your library already has %1. Replace it?").arg((old ? *old : device).fullName());
    }
    else if (std::any_of(builtIn.begin(), builtIn.end(), [&](const Device &d) { return d.id == deviceIdFor(device.id); }))
        question = DeviceDialog::tr("%1 is built in. Use this one in its place? Deleting it brings the built-in one back.")
                       .arg(device.fullName());
    if (!question.isEmpty() && QMessageBox::question(parent, title, question) != QMessageBox::Yes)
        return false;
    if (!libraryStore::saveDevice(folder, *checked, &error)) {
        QMessageBox::warning(parent, title, error);
        return false;
    }
    return true;
}

} // namespace tbh::app
