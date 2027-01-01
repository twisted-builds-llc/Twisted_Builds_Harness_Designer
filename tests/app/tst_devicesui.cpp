// SPDX-License-Identifier: GPL-3.0-or-later
// #31: the built-in devices themselves, the dialog that adds them, and locking in the editors.
#include "Autosave.h"
#include "Document.h"
#include "LibraryStore.h"
#include "PartWarnings.h"
#include "SelectionModel.h"
#include "io/HarnessJson.h"
#include "schematic/SchematicItems.h"
#include "schematic/SchematicScene.h"
#include "schematic/SchematicView.h"
#include "ui/ConnectorEdits.h"
#include "ui/DeviceDialog.h"
#include "ui/MainWindow.h"
#include "ui/PartImage.h"
#include "ui/theme/Theme.h"
#include "ui/properties/ConnectorPanel.h"

#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QTreeWidget>
#include <QUndoStack>

using namespace tbh;
using namespace tbh::app;
using namespace Qt::StringLiterals;

namespace {

const Device *byId(const QString &id)
{
    for (const Device &d : libraryStore::builtInDevices())
        if (d.id == id)
            return &d;
    return nullptr;
}

// Of the test's own app data.
void clearDevices()
{
    QDir(QFileInfo(libraryStore::devicePath({}, u"x"_s)).absolutePath()).removeRecursively();
}

QPushButton *button(const QWidget &parent, const QString &text)
{
    for (QPushButton *b : parent.findChildren<QPushButton *>())
        if (b->text().remove(u'&') == text)
            return b;
    return nullptr;
}

// Presses `button` in the next message box.
void answer(QMessageBox::StandardButton button)
{
    QTimer::singleShot(0, qApp, [button] {
        if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
            box->button(button)->click();
    });
}

} // namespace

class TestDevicesUi : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(u"tbh-tests"_s);
        QCoreApplication::setApplicationName(u"tst_devicesui"_s);
        QSettings().clear();
        clearDevices();
    }
    void cleanup() { clearDevices(); }

    // Every file in resources/device-library is right, has its own id, and can be used and saved.
    void everyDevice()
    {
        QStringList problems;
        const std::vector<Device> &devices = libraryStore::builtInDevices(&problems);
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join(u'\n')));
        QVERIFY(devices.size() >= 204); // those of Loomwerks and of contributed_pinouts
        QSet<QString> ids;
        Harness h;
        for (const Device &d : devices) {
            QVERIFY2(!ids.contains(d.id), qPrintable(d.id));
            ids.insert(d.id);
            QVERIFY2(QFile::exists(u":/device-library/%1.json"_s.arg(d.id)), qPrintable(d.id)); // named after it
            QVERIFY2(!d.sourceTitle.isEmpty(), qPrintable(d.id));
            QVERIFY2(readDevice(writeDevice(d), nullptr) == d, qPrintable(d.id));
            QVERIFY2(d.sourceUrl.startsWith(u"https://"_s), qPrintable(d.id));
            for (size_t i = 0; i < d.plugs.size(); ++i) {
                for (const DevicePin &pin : d.plugs[i].pins) // N/C if not used, never blank
                    QVERIFY2(!pin.circuit.trimmed().isEmpty(), qPrintable(d.id + u' ' + pin.label));
                h.connectors.push_back(deviceConnector(d, i));
                if (d.plugs[i].face)
                    QVERIFY2(!partImage::size(h.connectors.back().picture).isEmpty(), qPrintable(d.id));
            }
        }
        QString error;
        const auto read = io::deserializeHarness(io::serializeHarness(h), &error);
        QVERIFY2(read, qPrintable(error));
        QCOMPARE(read->connectors, h.connectors);
    }

    // Plug A of the M150 as MoTeC's datasheet has it, and the order in the list.
    void spotCheck()
    {
        const Device *m150 = byId(u"motec-m150"_s);
        QVERIFY(m150);
        QCOMPARE(m150->plugs.size(), size_t(4));
        QCOMPARE(m150->plugs[0].pins[27].label, u"A28"_s);
        QCOMPARE(m150->plugs[0].pins[27].circuit, u"CAN 3 high"_s);
        QCOMPARE(m150->plugs[1].pins[12].circuit, u"Battery positive"_s); // B13
    }

    // Group, then maker, then device; the list can show one group or one kind.
    void sortedByGroup()
    {
        DeviceDialog dialog{QString()};
        const auto *tree = dialog.findChild<QTreeWidget *>();
        QStringList groups;
        for (int i = 0; i < tree->topLevelItemCount(); ++i)
            groups << tree->topLevelItem(i)->text(0);
        QCOMPARE(groups, (QStringList{u"Aftermarket ECUs"_s, u"Aftermarket devices"_s, u"Factory ECUs"_s,
                                      u"Factory sensors and devices"_s}));
        QCOMPARE(tree->topLevelItem(0)->child(0)->text(0), u"AEM"_s);
        QCOMPARE(tree->topLevelItem(2)->child(0)->text(0), u"Audi"_s);
        QCOMPARE(tree->topLevelItem(3)->child(0)->text(0), u"Bosch"_s);
        QVERIFY(tree->topLevelItem(2)->isExpanded());
        QVERIFY(!tree->topLevelItem(2)->child(0)->isExpanded()); // makers open once there is less to show

        QComboBox *show = nullptr;
        for (QComboBox *combo : dialog.findChildren<QComboBox *>())
            if (combo->findText(u"Factory ECUs"_s) >= 0)
                show = combo;
        QVERIFY(show);
        show->setCurrentIndex(show->findText(u"Factory ECUs"_s));
        QCOMPARE(tree->topLevelItemCount(), 1);
        QVERIFY(tree->topLevelItem(0)->child(0)->isExpanded());
        QCOMPARE(dialog.device()->group, DeviceGroup::FactoryEcu);
        show->setCurrentIndex(show->findText(u"Sensors"_s)); // a kind: in two groups
        QCOMPARE(tree->topLevelItemCount(), 2);

        // Its controller is inside the transmission.
        QCOMPARE(byId(u"gm-6l80-6l90-transmission"_s)->group, DeviceGroup::FactoryEcu);
        // The GDI driver works with an ECU but isn't one.
        QCOMPARE(byId(u"ecumaster-gdi-driver"_s)->group, DeviceGroup::AftermarketDevice);
        QCOMPARE(byId(u"motec-m150"_s)->group, DeviceGroup::AftermarketEcu);
    }

    // A click on a maker's name opens it, another closes it; the arrow and the devices work as before.
    void clickOpensMaker()
    {
        DeviceDialog dialog{QString()};
        dialog.show();
        auto *tree = dialog.findChild<QTreeWidget *>();
        QTreeWidgetItem *holley = nullptr;
        for (int i = 0; i < tree->topLevelItem(0)->childCount(); ++i)
            if (tree->topLevelItem(0)->child(i)->text(0) == u"Holley"_s)
                holley = tree->topLevelItem(0)->child(i);
        QVERIFY(holley);
        auto click = [&](QTreeWidgetItem *item, int dx) {
            tree->scrollToItem(item);
            const QRect r = tree->visualItemRect(item);
            QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, {r.left() + dx, r.center().y()});
            QTest::qWait(QApplication::doubleClickInterval() + 50); // the next one is a click of its own
        };
        QVERIFY(!holley->isExpanded());
        click(holley, 15);
        QVERIFY(holley->isExpanded());
        click(holley->child(0), 15);
        QCOMPARE(dialog.device()->manufacturer, u"Holley"_s);
        QVERIFY(holley->isExpanded());
        click(holley, 15);
        QVERIFY(!holley->isExpanded());
        click(holley, -tree->indentation() / 2); // the arrow: once, not twice
        QVERIFY(holley->isExpanded());
        click(tree->topLevelItem(0), 15); // a group
        QVERIFY(!tree->topLevelItem(0)->isExpanded());
    }

    // Kind and group start blank, and nothing is saved before both are picked.
    void groupOfOwnDevice()
    {
        SaveDeviceDialog save(u"your library"_s, {});
        const QList<QComboBox *> boxes = save.findChildren<QComboBox *>();
        QCOMPARE(boxes.size(), 3);
        QVERIFY(boxes[0]->isHidden()); // nothing to update
        QComboBox *kind = boxes[1], *group = boxes[2];
        QCOMPARE(kind->currentIndex(), -1);
        QCOMPARE(group->currentIndex(), -1);
        save.findChildren<QLineEdit *>()[0]->setText(u"GM"_s);
        save.findChildren<QLineEdit *>()[1]->setText(u"TPS"_s);
        QVERIFY(!button(save, u"Save"_s)->isEnabled());
        kind->setCurrentIndex(kind->findText(u"Sensors"_s));
        QCOMPARE(group->currentIndex(), -1);
        QVERIFY(!button(save, u"Save"_s)->isEnabled());
        group->setCurrentIndex(group->findText(u"Factory sensors and devices"_s));
        QVERIFY(button(save, u"Save"_s)->isEnabled());
        QCOMPARE(save.device().kind, DeviceKind::Sensor);
        QCOMPARE(save.device().group, DeviceGroup::FactoryDevice);
    }

    // Pins as the contributed sheets have them.
    void contributed()
    {
        const Device *s3 = byId(u"haltech-nexus-s3"_s); // Haltech HT-182200 wiring diagram
        QVERIFY(s3);
        QCOMPARE(s3->plugs[0].partNumber, u"4-1437290-0"_s);
        QCOMPARE(s3->plugs[0].pins[22].circuit, u"CAN 1 high"_s); // A23
        QCOMPARE(s3->plugs[1].pins[27].circuit, u"AVI 11"_s);     // C28
        const Device *mr2 = byId(u"toyota-3s-gte-ecu-st185-st205-sw20"_s);
        QVERIFY(mr2);
        QCOMPARE(mr2->group, DeviceGroup::FactoryEcu);
        QVERIFY(mr2->notes.contains(u"the factory ECU has more"_s));
        const Device *lsu = byId(u"bosch-lsu-4-9"_s);
        QVERIFY(lsu);
        QCOMPARE(lsu->plugs[0].pins[3].circuit, u"Heater +12V"_s);
    }

    void dialog()
    {
        DeviceDialog dialog{QString()};
        QVERIFY(dialog.device()); // the first one
        auto *search = dialog.findChild<QLineEdit *>();
        search->setText(u"ic-7"_s);
        QCOMPARE(dialog.device()->id, u"haltech-ic-7"_s);
        QCOMPARE(dialog.plugs(), std::vector<size_t>{0});
        // Later firmware names pin A26 (row 25).
        auto *pins = dialog.findChild<QTableWidget *>();
        QCOMPARE(pins->rowCount(), 34);
        QCOMPARE(pins->item(25, 1)->text(), u"N/C"_s);
        QComboBox *firmware = nullptr;
        for (QComboBox *combo : dialog.findChildren<QComboBox *>())
            if (combo->findData(u"Phase One"_s) >= 0)
                firmware = combo;
        QVERIFY(firmware);
        firmware->setCurrentIndex(1);
        QCOMPARE(dialog.firmware(), u"Phase One"_s);
        QCOMPARE(pins->item(25, 1)->text(), u"DPO 1"_s);

        // Another device starts over: every plug ticked, no firmware.
        search->setText(u"m150"_s);
        QCOMPARE(dialog.device()->id, u"motec-m150"_s);
        QCOMPARE(dialog.firmware(), QString());
        QCOMPARE(dialog.plugs().size(), size_t(4));
        auto *plugs = dialog.findChild<QListWidget *>();
        auto *add = dialog.findChild<QPushButton *>();
        for (QPushButton *button : dialog.findChildren<QPushButton *>())
            if (button->isDefault())
                add = button;
        for (int i = 0; i < 4; ++i)
            plugs->item(i)->setCheckState(Qt::Unchecked);
        QVERIFY(!add->isEnabled());
        plugs->item(2)->setCheckState(Qt::Checked);
        QCOMPARE(dialog.plugs(), std::vector<size_t>{2});
        QVERIFY(add->isEnabled());

        search->setText(u"no such thing"_s);
        QVERIFY(!dialog.device());
        QVERIFY(!add->isEnabled());
        search->clear();
        QVERIFY(dialog.device());
    }

    // Two plugs at a time, in one undo step, clear of each other and of what is there.
    void addToSheet()
    {
        Document document;
        SelectionModel selection(document.model());
        SchematicView view(&document, &selection);
        view.resize(900, 700);
        view.show();
        const Device *m150 = byId(u"motec-m150"_s);
        view.addDevice(*m150, {0, 2}, {});
        const Harness &h = document.model()->harness();
        QCOMPARE(h.connectors.size(), size_t(2));
        QCOMPARE(selection.selection().connectors.size(), 2);
        QCOMPARE(h.connectors[0].label, u"M150 A"_s);
        QCOMPARE(h.connectors[1].label, u"M150 C"_s);
        QCOMPARE(document.undoStack()->count(), 1);

        view.addDevice(*m150, {0}, {}); // a second one
        QCOMPARE(h.connectors.size(), size_t(3));
        QVERIFY(h.connectors[2].label != h.connectors[0].label);
        QVERIFY(h.connectors[2].pinoutLocked);
        for (size_t i = 0; i < 3; ++i)
            for (size_t j = i + 1; j < 3; ++j)
                QVERIFY(!view.schematicScene()->connectorItem(h.connectors[i].id)->sceneBoundingRect().intersects(
                    view.schematicScene()->connectorItem(h.connectors[j].id)->sceneBoundingRect()));
        document.undoStack()->undo();
        document.undoStack()->undo();
        QVERIFY(h.connectors.empty());
    }

    void lockedInProperties()
    {
        Document document;
        Harness h;
        h.connectors = {deviceConnector(*byId(u"motec-m150"_s), 1)};
        document.model()->reset(h);
        const QString id = h.connectors[0].id;
        ConnectorPanel panel(&document);
        panel.setConnector(id);
        PinTableModel pins(&document);
        pins.setConnector(id);
        auto connector = [&]() -> const Connector & { return document.model()->harness().connectors[0]; };

        const QModelIndex label = pins.index(0, PinTableModel::Label), circuit = pins.index(0, PinTableModel::Circuit),
                          terminal = pins.index(0, PinTableModel::Terminal);
        QVERIFY(!(pins.flags(label) & Qt::ItemIsEditable));
        QVERIFY(!(pins.flags(circuit) & Qt::ItemIsEditable));
        QVERIFY(pins.flags(terminal) & Qt::ItemIsEditable);
        // Pasted over all three: only the terminal takes it.
        pins.setCellTexts({{label, u"X"_s}, {circuit, u"Boost"_s}, {terminal, u"T-1"_s}});
        QCOMPARE(connector().pins[0].label, u"B1"_s);
        QCOMPARE(connector().pins[0].circuitText, u"Half bridge output 9"_s);
        QCOMPARE(connector().pins[0].terminalPartNumber, u"T-1"_s);

        auto *lock = panel.findChild<QPushButton *>(u"pinoutLock"_s);
        auto *count = panel.findChild<QSpinBox *>();
        for (QSpinBox *box : panel.findChildren<QSpinBox *>())
            if (box->value() == 26)
                count = box;
        QVERIFY(!count->isEnabled());
        lock->click();
        QVERIFY(!connector().pinoutLocked);
        QVERIFY(count->isEnabled());
        QVERIFY(pins.setCellTexts({{circuit, u"Boost control"_s}}));
        QCOMPARE(connector().pins[0].circuitText, u"Boost control"_s);
        lock->click();
        QVERIFY(connector().pinoutLocked);
        QCOMPARE(connector().pins[0].circuitText, u"Boost control"_s);
        document.undoStack()->undo();
        QVERIFY(!connector().pinoutLocked);
    }

    void asksBeforeChangingPins()
    {
        Document document;
        Harness h;
        h.connectors = {deviceConnector(*byId(u"motec-m150"_s), 1)};
        document.model()->reset(h);
        const QString id = h.connectors[0].id;
        auto connector = [&]() -> const Connector & { return document.model()->harness().connectors[0]; };
        answer(QMessageBox::Cancel);
        QVERIFY(!changePinCount(nullptr, &document, id, 27));
        QCOMPARE(connector().pins.size(), size_t(26));
        QVERIFY(connector().pinoutLocked);
        answer(QMessageBox::Yes);
        QVERIFY(changePinCount(nullptr, &document, id, 27));
        QCOMPARE(connector().pins.size(), size_t(27));
        QVERIFY(!connector().pinoutLocked);
    }

    // Drawn connectors become a device of the user's own, which can be given away, imported and deleted.
    void ownDevice()
    {
        Connector c;
        c.id = newId();
        c.label = u"J1"_s;
        c.partNumber = u"AC-2"_s;
        c.pins.resize(2);
        c.pins[0].label = u"1"_s;
        c.pins[0].circuitText = u"Fan"_s;
        c.pins[1].label = u"1"_s;
        QVERIFY(!deviceProblem({}).isEmpty());
        QVERIFY(deviceProblem({c}).contains(u"J1"_s)); // pin 1 twice
        c.pins[1].label = u"2"_s;
        QCOMPARE(deviceProblem({c}), QString());

        SaveDeviceDialog save(u"your library"_s, {c});
        QVERIFY(!button(save, u"Save"_s)->isEnabled());
        const QList<QLineEdit *> fields = save.findChildren<QLineEdit *>();
        fields[0]->setText(u"Acme"_s);
        fields[1]->setText(u"Box 9"_s);
        for (QComboBox *box : save.findChildren<QComboBox *>())
            box->setCurrentIndex(box->count() > 1 ? 1 : 0);
        QVERIFY(button(save, u"Save"_s)->isEnabled());
        QVERIFY(saveDeviceAsking(nullptr, {}, save.device()));
        const QString path = libraryStore::devicePath({}, u"acme-box-9"_s);
        QVERIFY(QFile::exists(path));

        // Listed by maker among the built-in ones, and only this one can be deleted.
        DeviceDialog dialog{QString()};
        QVERIFY(!button(dialog, u"Delete..."_s)->isEnabled() || dialog.device()->id == u"acme-box-9"_s);
        dialog.reload(u"acme-box-9"_s);
        QCOMPARE(dialog.device()->id, u"acme-box-9"_s);
        QCOMPARE(dialog.device()->plugs[0].pins[0].circuit, u"Fan"_s);
        QVERIFY(button(dialog, u"Delete..."_s)->isEnabled());

        // Given to someone, who already has it or not.
        QTemporaryDir other;
        const QString file = other.filePath(u"from a friend.json"_s);
        Device theirs = *dialog.device();
        theirs.plugs[0].pins[0].circuit = u"Pump"_s;
        QVERIFY(libraryStore::writeDeviceFile(file, theirs, nullptr));
        answer(QMessageBox::No);
        dialog.importFiles({file});
        QCOMPARE(libraryStore::readDeviceFile(path, nullptr)->plugs[0].pins[0].circuit, u"Fan"_s);
        answer(QMessageBox::Yes);
        dialog.importFiles({file});
        QCOMPARE(dialog.device()->plugs[0].pins[0].circuit, u"Pump"_s);

        answer(QMessageBox::Yes);
        button(dialog, u"Delete..."_s)->click();
        QVERIFY(!QFile::exists(path));
        QCOMPARE(libraryStore::listDevices().size(), libraryStore::builtInDevices().size());
    }

    // Changed in the drawing and saved over the old one, under a corrected name: still one device.
    void updateOwnDevice()
    {
        Device mine = *byId(u"motec-m150"_s);
        mine.id = u"acme-bxo"_s;
        mine.manufacturer = u"Acme"_s;
        mine.name = u"Bxo"_s;
        mine.shortName.clear();
        mine.notes = u"Mind the gap."_s;
        QVERIFY(libraryStore::saveDevice({}, mine, nullptr));
        Connector c = deviceConnector(mine, 1);
        c.pins[0].circuitText = u"Corrected"_s;
        c.picture = "photo";
        SaveDeviceDialog save(u"your library"_s, {c}, updatableDevices({}, {c}));
        auto *target = save.findChild<QComboBox *>(u"deviceTarget"_s);
        QCOMPARE(target->currentText(), u"A new device"_s); // never an update unless picked
        QVERIFY(!button(save, u"Save"_s)->isEnabled());
        target->setCurrentIndex(target->findText(u"Update Acme Bxo"_s));
        QVERIFY(button(save, u"Update"_s)->isEnabled()); // filled in from the saved one
        QCOMPARE(save.device().notes, u"Mind the gap."_s);
        save.findChildren<QLineEdit *>()[1]->setText(u"Box"_s);
        answer(QMessageBox::Yes);
        QVERIFY(saveDeviceAsking(nullptr, {}, save.device()));
        QCOMPARE(libraryStore::listDevices().size(), libraryStore::builtInDevices().size() + 1);
        const auto read = libraryStore::readDeviceFile(libraryStore::devicePath({}, u"acme-bxo"_s), nullptr);
        QVERIFY(read);
        QCOMPARE(read->name, u"Box"_s);
        QCOMPARE(read->plugs.size(), size_t(4));
        QCOMPARE(read->plugs[1].pins[0].circuit, u"Corrected"_s);
        QCOMPARE(read->plugs[1].picture, QByteArray("photo"));
        QVERIFY(read->plugs[0] == mine.plugs[0]);

        target->setCurrentIndex(0); // a new device after all: blank
        QVERIFY(!button(save, u"Save"_s)->isEnabled());
        QCOMPARE(save.device().plugs.size(), size_t(1));
    }

    // Dale's GM P01 and P59 plugs come with their pictures.
    void picturesShipped()
    {
        for (const QString &id : {u"gm-gm-p01-blue-connector"_s, u"gm-gm-p01-red-connector"_s,
                                  u"gm-gm-p59-blue-connector"_s, u"gm-gm-p59-green-connector"_s}) {
            const Device *d = byId(id);
            QVERIFY(d);
            const Connector c = deviceConnector(*d, 0);
            QCOMPARE(c.pins.size(), size_t(80));
            QVERIFY(!partImage::size(c.picture).isEmpty());
        }
        QCOMPARE(deviceConnector(*byId(u"gm-gm-p01-blue-connector"_s), 0).label, u"GM P01 Blue"_s);
        QCOMPARE(deviceConnector(*byId(u"gm-gm-p59-blue-connector"_s), 0).label, u"GM P59 Blue"_s);
    }

    // One with a built-in device's id takes its place until it is deleted; a bad file is named.
    void ownBeforeBuiltIn()
    {
        Device mine = *byId(u"motec-m150"_s);
        mine.plugs[0].pins[0].circuit = u"Corrected"_s;
        answer(QMessageBox::No);
        QVERIFY(!saveDeviceAsking(nullptr, {}, mine));
        answer(QMessageBox::Yes);
        QVERIFY(saveDeviceAsking(nullptr, {}, mine));
        QStringList warnings;
        auto devices = libraryStore::listDevices(&warnings);
        QCOMPARE(devices.size(), libraryStore::builtInDevices().size());
        const auto found = std::find_if(devices.begin(), devices.end(), [](const auto &d) { return d.device.id == u"motec-m150"; });
        QCOMPARE(found->device.plugs[0].pins[0].circuit, u"Corrected"_s);
        QVERIFY(!found->path.isEmpty());
        QVERIFY(warnings.isEmpty());

        QFile bad(libraryStore::devicePath({}, u"bad"_s));
        QVERIFY(bad.open(QIODevice::WriteOnly));
        bad.write("{ nonsense");
        bad.close();
        QCOMPARE(libraryStore::listDevices(&warnings).size(), libraryStore::builtInDevices().size());
        QCOMPARE(warnings.size(), 1);
        QVERIFY(warnings[0].contains(u"bad.json"_s));
    }

    // Through the menus: placed, saved under another name, and there to place again.
    void fromTheMenus()
    {
        QDir(Autosave::recoveryDirectory()).removeRecursively();
        Theme theme;
        MainWindow window(&theme);
        window.show();
        auto *view = window.findChild<SchematicView *>();
        view->addDevice(*byId(u"motec-m150"_s), {1}, {}); // left selected
        QAction *save = nullptr;
        for (QAction *action : window.findChildren<QAction *>())
            if (action->text().remove(u'&') == u"Add Selection to Connector Library..."_s)
                save = action;
        QVERIFY(save);
        QTimer::singleShot(0, qApp, [] {
            auto *dialog = qobject_cast<SaveDeviceDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            dialog->findChildren<QLineEdit *>()[0]->setText(u"Mine"_s);
            dialog->findChildren<QLineEdit *>()[1]->setText(u"Box"_s);
            for (QComboBox *box : dialog->findChildren<QComboBox *>())
                if (box->objectName() != u"deviceTarget") // stays a new device; the M150 is only offered
                    box->setCurrentIndex(1);
            QCOMPARE(dialog->findChild<QComboBox *>(u"deviceTarget"_s)->count(), 2);
            dialog->accept();
        });
        save->trigger();
        const auto device = libraryStore::readDeviceFile(libraryStore::devicePath({}, u"mine-box"_s), nullptr);
        QVERIFY(device);
        QCOMPARE(device->plugs.size(), size_t(1));
        QCOMPARE(device->plugs[0].pins.size(), size_t(26));
        if (const QString dir = qEnvironmentVariable("TBH_SCREENSHOT_DIR"); !dir.isEmpty())
            QVERIFY(window.grab().save(dir + u"/device-toolbar.png"_s));
    }

    // A team's shared folder: its devices are listed, and deleted only if edits go to that library.
    void sharedFolder()
    {
        QTemporaryDir shared;
        Device d = *byId(u"motec-m150"_s);
        d.id = u"team-box"_s;
        d.manufacturer = u"Team"_s;
        QVERIFY(libraryStore::saveDevice(shared.path(), d, nullptr));
        libraryStore::setLibraryFolders({shared.path()});
        DeviceDialog reader{QString()};
        reader.reload(u"team-box"_s);
        QCOMPARE(reader.device()->id, u"team-box"_s);
        QVERIFY(!button(reader, u"Delete..."_s)->isEnabled());
        DeviceDialog writer(shared.path());
        writer.reload(u"team-box"_s);
        QVERIFY(button(writer, u"Delete..."_s)->isEnabled());
        libraryStore::setLibraryFolders({});
    }

    void screenshots()
    {
        const QString dir = qEnvironmentVariable("TBH_SCREENSHOT_DIR");
        if (dir.isEmpty())
            QSKIP("TBH_SCREENSHOT_DIR not set");
        DeviceDialog dialog{QString()};
        dialog.show();
        QTest::qWait(50);
        QVERIFY(dialog.grab().save(dir + u"/device-groups.png"_s));
        for (const auto &[search, file] : {std::pair{u"nexus"_s, u"device-nexus"_s}, {u"ic-7"_s, u"device-ic7"_s},
                                           {u"bussmann"_s, u"device-bussmann"_s}}) {
            dialog.findChild<QLineEdit *>()->setText(search);
            QTest::qWait(50);
            QVERIFY(dialog.grab().save(dir + u'/' + file + u".png"_s));
        }
        SaveDeviceDialog save(u"your library"_s, {deviceConnector(*byId(u"motec-m150"_s), 0)});
        save.show();
        QTest::qWait(50);
        QVERIFY(save.grab().save(dir + u"/device-save.png"_s));
        const Device gm = *byId(u"gm-gm-p01-blue-connector"_s);
        QVERIFY(libraryStore::saveDevice({}, gm, nullptr));
        SaveDeviceDialog update(u"your library"_s, {deviceConnector(gm, 0)}, updatableDevices({}, {deviceConnector(gm, 0)}));
        update.show();
        QTest::qWait(50);
        QVERIFY(update.grab().save(dir + u"/device-update.png"_s));
        dialog.reload(gm.id);
        dialog.findChild<QLineEdit *>()->setText(u"p01"_s);
        QTest::qWait(50);
        QVERIFY(dialog.grab().save(dir + u"/device-gm.png"_s));
        Document document;
        SelectionModel selection(document.model());
        SchematicView view(&document, &selection);
        view.resize(1300, 900);
        view.show();
        view.addDevice(*byId(u"haltech-nexus-r5"_s), {0, 1}, {});
        ConnectorPanel panel(&document);
        panel.setConnector(document.model()->harness().connectors[0].id);
        panel.resize(460, 900);
        panel.show();
        QTest::qWait(50);
        QVERIFY(view.grab().save(dir + u"/device-schematic.png"_s));
        QVERIFY(panel.grab().save(dir + u"/device-properties.png"_s));
        panel.hide(); // gives up the focus while the panel is whole
    }
};

QTEST_MAIN(TestDevicesUi)
#include "tst_devicesui.moc"
