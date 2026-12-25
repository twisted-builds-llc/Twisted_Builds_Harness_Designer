// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/LibraryPartsPages.h"

#include "bom/WireColorDelegate.h"
#include "calc/Idents.h"
#include "model/Library.h"
#include "model/PinLabels.h"
#include "model/Queries.h"
#include "ui/FileFolders.h"
#include "ui/PartImage.h"
#include "ui/TableColumns.h"
#include "ui/WireColors.h"
#include "ui/properties/PanelWidgets.h"

#include <QClipboard>
#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QGuiApplication>
#include <QMessageBox>
#include <QPainter>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <climits>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTableWidget>
#include <QVBoxLayout>

namespace tbh::app {

bool matchesFilter(const QString &filter, const QStringList &fields)
{
    if (filter.trimmed().isEmpty())
        return true;
    for (const QString &field : fields) {
        if (field.contains(filter.trimmed(), Qt::CaseInsensitive))
            return true;
    }
    return false;
}

void sortOnHeaderClick(QTableWidget *table)
{
    QHeaderView *header = table->horizontalHeader();
    header->setSectionsClickable(true);
    header->setSortIndicatorShown(true);
    header->setSortIndicator(-1, Qt::AscendingOrder); // no arrow until the first click
    // The header flips its indicator on a click; sort to it. Not setSortingEnabled(): that
    // re-sorts on every edit, moving the row being typed in.
    QObject::connect(header, &QHeaderView::sortIndicatorChanged, table, [table](int logical, Qt::SortOrder order) {
        if (logical >= 0)
            table->sortItems(logical, order);
    });
}

using namespace Qt::StringLiterals;

namespace {

// "a, b, c" <-> {"a", "b", "c"}; empty items dropped.
QString joinList(const QStringList &list)
{
    return list.join(u", "_s);
}

QStringList splitList(const QString &text)
{
    QStringList list;
    for (const QString &item : text.split(u',', Qt::SkipEmptyParts)) {
        if (!item.trimmed().isEmpty())
            list << item.trimmed();
    }
    return list;
}

QString number(std::optional<double> value)
{
    return value ? QLocale().toString(*value, 'g', 6) : QString();
}

// Empty text: nullopt, ok. Otherwise a positive number or not ok.
std::optional<double> parseOptionalNumber(const QString &text, bool *ok)
{
    *ok = true;
    if (text.trimmed().isEmpty())
        return std::nullopt;
    double value = QLocale().toDouble(text.trimmed(), ok);
    if (!*ok)
        value = QLocale::c().toDouble(text.trimmed(), ok);
    if (!*ok || value <= 0) {
        *ok = false;
        return std::nullopt;
    }
    return value;
}

QString pinPartKindName(PinPartKind kind)
{
    switch (kind) {
    case PinPartKind::Seal:
        return PinPartsPage::tr("Seal");
    case PinPartKind::Plug:
        return PinPartsPage::tr("Plug");
    case PinPartKind::Terminal:
        break;
    }
    return PinPartsPage::tr("Terminal");
}


} // namespace

// ---- ConnectorPartsPage -----------------------------------------------------------

ConnectorPartsPage::ConnectorPartsPage(QWidget *parent)
    : QWidget(parent)
    , m_filter(new QLineEdit(this))
    , m_list(new QListWidget(this))
    , m_form(new QWidget(this))
    , m_partNumber(new QLineEdit(m_form))
    , m_manufacturer(new QLineEdit(m_form))
    , m_family(new QLineEdit(m_form))
    , m_description(new QLineEdit(m_form))
    , m_gender(new QComboBox(m_form))
    , m_cavities(new QLineEdit(m_form))
    , m_cavityCount(new QLabel(m_form))
    , m_cavitySizes(new QLineEdit(m_form))
    , m_terminals(new QLineEdit(m_form))
    , m_seals(new QLineEdit(m_form))
    , m_plugs(new QLineEdit(m_form))
    , m_imagePreview(new QLabel(m_form))
    , m_removeImage(new QPushButton(tr("Remove"), m_form))
    , m_accessories(new QLineEdit(m_form))
{
    m_filter->setPlaceholderText(tr("Filter by part number, family, maker..."));
    m_filter->setClearButtonEnabled(true);
    m_filter->setAccessibleName(tr("Filter connector housings"));
    m_list->setAccessibleName(tr("Connector housings"));
    m_gender->addItem(tr("None"), int(Gender::None));
    m_gender->addItem(tr("Male (pins)"), int(Gender::Male));
    m_gender->addItem(tr("Female (sockets)"), int(Gender::Female));
    m_partNumber->setAccessibleName(tr("Housing part number"));
    m_manufacturer->setAccessibleName(tr("Housing manufacturer"));
    m_family->setAccessibleName(tr("Housing family"));
    m_description->setAccessibleName(tr("Housing description"));
    m_gender->setAccessibleName(tr("Housing contacts"));
    m_cavities->setAccessibleName(tr("Cavity labels"));
    m_terminals->setAccessibleName(tr("Compatible terminals"));
    m_seals->setAccessibleName(tr("Compatible seals"));
    m_plugs->setAccessibleName(tr("Compatible cavity plugs"));
    m_cavities->setToolTip(tr("Cavity labels in order, as a pattern: \"1-12\", \"A1-A8, B1-B8\" or a list."));
    m_cavitySizes->setAccessibleName(tr("Contact sizes of the cavities"));
    m_cavitySizes->setPlaceholderText(tr("e.g. 20: 1-26; 16: 27-29"));
    m_cavitySizes->setToolTip(tr("For housings that take more than one contact size (Deutsch HDP, MIL-DTL-38999...): "
                                 "each size and its cavities, separated by \";\". The pin table then offers only "
                                 "the terminals, seals and plugs of each cavity's size. Leave empty when all "
                                 "cavities take the same contacts."));
    for (QLineEdit *edit : {m_terminals, m_seals, m_plugs})
        edit->setToolTip(tr("Part numbers made for this housing, separated by commas."));
    m_accessories->setAccessibleName(tr("Housing accessories"));
    m_accessories->setPlaceholderText(tr("e.g. Wedgelock: W2S; TPA: 1234-567 x2"));
    m_accessories->setToolTip(tr("Parts every connector of this housing needs besides its cavity parts, such as "
                                 "a wedgelock, TPA, CPA or cover: each as \"name: part number\", separated by "
                                 "\";\", with \"x2\" after the part number for more than one. Counted in the BOM "
                                 "for each connector."));

    auto *add = new QPushButton(tr("Add"), this);
    auto *duplicate = new QPushButton(tr("Duplicate"), this);
    auto *remove = new QPushButton(tr("Remove"), this);
    duplicate->setToolTip(tr("Copy the selected housing, e.g. for another keying or color."));
    auto *left = new QWidget(this);
    auto *leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->addWidget(m_filter);
    leftLayout->addWidget(m_list, 1);
    auto *buttons = new QHBoxLayout;
    buttons->addWidget(add);
    buttons->addWidget(duplicate);
    buttons->addWidget(remove);
    leftLayout->addLayout(buttons);

    auto *cavityRow = new QHBoxLayout;
    cavityRow->addWidget(m_cavities, 1);
    cavityRow->addWidget(m_cavityCount);
    auto *form = new QFormLayout(m_form);
    form->addRow(tr("Part number:"), m_partNumber);
    form->addRow(tr("Manufacturer:"), m_manufacturer);
    form->addRow(tr("Family:"), m_family);
    form->addRow(tr("Description:"), m_description);
    form->addRow(tr("Contacts:"), m_gender);
    form->addRow(tr("Cavities:"), cavityRow);
    form->addRow(tr("Contact sizes:"), m_cavitySizes);
    form->addRow(tr("Terminals:"), m_terminals);
    form->addRow(tr("Seals:"), m_seals);
    form->addRow(tr("Cavity plugs:"), m_plugs);
    form->addRow(tr("Accessories:"), m_accessories);
    auto *chooseImage = new QPushButton(tr("Choose..."), m_form);
    chooseImage->setAccessibleName(tr("Choose a picture of the housing"));
    chooseImage->setToolTip(tr("A PNG, JPEG or SVG picture of the housing, e.g. its mating face with the cavity "
                               "numbers. It prints on the Connector Views sheet of the build package and is kept in "
                               "the harness files that use the housing."));
    auto *pasteImage = new QPushButton(tr("Paste"), m_form);
    pasteImage->setAccessibleName(tr("Paste a picture of the housing"));
    pasteImage->setToolTip(tr("Use the picture on the clipboard, e.g. a screenshot of the datasheet"));
    m_removeImage->setAccessibleName(tr("Remove the picture of the housing"));
    m_imagePreview->setAccessibleName(tr("Picture of the housing"));
    m_imagePreview->setFixedHeight(110);
    m_imagePreview->setMinimumWidth(150);
    m_imagePreview->setAlignment(Qt::AlignCenter);
    m_imagePreview->setFrameShape(QFrame::StyledPanel);
    auto *imageButtons = new QVBoxLayout;
    imageButtons->addWidget(chooseImage);
    imageButtons->addWidget(pasteImage);
    imageButtons->addWidget(m_removeImage);
    imageButtons->addStretch();
    auto *imageRow = new QHBoxLayout;
    imageRow->addWidget(m_imagePreview, 1);
    imageRow->addLayout(imageButtons);
    form->addRow(tr("Picture:"), imageRow);
    connect(chooseImage, &QPushButton::clicked, this, &ConnectorPartsPage::chooseImage);
    connect(pasteImage, &QPushButton::clicked, this, &ConnectorPartsPage::pasteImage);
    connect(m_removeImage, &QPushButton::clicked, this, [this] {
        m_viewImage.clear();
        showImage();
    });

    auto *splitter = new QSplitter(this);
    splitter->addWidget(left);
    splitter->addWidget(m_form);
    splitter->setSizes({320, 460});
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(splitter);

    connect(m_filter, &QLineEdit::textChanged, this, &ConnectorPartsPage::applyFilter);
    connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) {
        QString error;
        if (!storeCurrent(&error)) {
            // Keep the invalid entry selected so it can be fixed.
            const QSignalBlocker blocker(m_list);
            m_list->setCurrentRow(m_current);
            m_cavityCount->setText(error);
            return;
        }
        show(row);
    });
    connect(m_cavities, &QLineEdit::textChanged, this, [this](const QString &text) {
        QString error;
        const auto labels = expandPinPattern(text, 1, false, &error);
        m_cavityCount->setText(labels ? tr("%n cavity(s)", nullptr, int(labels->size())) : error);
    });
    connect(add, &QPushButton::clicked, this, [this] {
        ConnectorPart part;
        part.partNumber = tr("NEW-PART");
        part.cavityLabels = {u"1"_s, u"2"_s};
        addPart(part);
    });
    connect(duplicate, &QPushButton::clicked, this, [this] {
        QString error;
        if (m_current < 0 || !storeCurrent(&error))
            return;
        ConnectorPart copy = m_parts[size_t(m_current)];
        copy.partNumber += tr(" (copy)");
        copy.approximate = false;
        addPart(copy);
    });
    connect(remove, &QPushButton::clicked, this, [this] {
        if (m_current < 0)
            return;
        m_parts.erase(m_parts.begin() + m_current);
        m_current = -1;
        reloadList(-1);
    });
    show(-1);
}

void ConnectorPartsPage::addPart(ConnectorPart part)
{
    QString error;
    if (!storeCurrent(&error))
        return;
    m_filter->clear();
    m_parts.push_back(std::move(part));
    m_current = -1;
    reloadList(int(m_parts.size()) - 1);
    m_partNumber->setFocus();
    m_partNumber->selectAll();
}

void ConnectorPartsPage::chooseImage()
{
    const QString path = QFileDialog::getOpenFileName(this, tr("Picture of the Housing"), fileFolders::pictureFolder(),
                                                      tr("Pictures (*.png *.jpg *.jpeg *.svg)"));
    if (path.isEmpty())
        return;
    fileFolders::rememberPicture(path);
    QFile file(path);
    QString error = file.open(QIODevice::ReadOnly) ? QString() : file.errorString();
    const QByteArray image = error.isEmpty() ? partImage::prepared(file.readAll(), &error) : QByteArray();
    if (image.isEmpty()) {
        QMessageBox::warning(this, tr("Picture of the Housing"), error);
        return;
    }
    m_viewImage = image;
    showImage();
}

void ConnectorPartsPage::pasteImage()
{
    QString error;
    const QByteArray image = partImage::prepared(QGuiApplication::clipboard()->image(), &error);
    if (image.isEmpty()) {
        QMessageBox::warning(this, tr("Picture of the Housing"), error);
        return;
    }
    m_viewImage = image;
    showImage();
}

void ConnectorPartsPage::showImage()
{
    m_removeImage->setEnabled(!m_viewImage.isEmpty());
    if (m_viewImage.isEmpty()) {
        m_imagePreview->setText(tr("None"));
        return;
    }
    // On white, as it prints: most are black line drawings.
    const qreal ratio = devicePixelRatioF();
    const QSizeF size = partImage::size(m_viewImage).scaled(320, 100, Qt::KeepAspectRatio);
    QPixmap pixmap((size * ratio).toSize().expandedTo(QSize(1, 1)));
    pixmap.setDevicePixelRatio(ratio);
    pixmap.fill(Qt::white);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    const bool shown = partImage::paint(painter, QRectF(QPointF(), size), m_viewImage);
    painter.end();
    if (shown)
        m_imagePreview->setPixmap(pixmap);
    else
        m_imagePreview->setText(tr("This picture cannot be read."));
}

void ConnectorPartsPage::load(const std::vector<ConnectorPart> &parts)
{
    m_parts = parts;
    m_current = -1;
    reloadList(m_parts.empty() ? -1 : 0);
}

void ConnectorPartsPage::reloadList(int select)
{
    {
        const QSignalBlocker blocker(m_list);
        m_list->clear();
        for (const ConnectorPart &p : m_parts) {
            QString text = p.partNumber;
            const QString detail = QStringList{p.family, p.description}.filter(QRegularExpression(u"\\S"_s)).join(u", "_s);
            if (!detail.isEmpty())
                text += u" — "_s + detail;
            if (p.approximate)
                text = tr("%1 (approx.)").arg(text);
            m_list->addItem(text);
        }
        m_list->setCurrentRow(select);
    }
    applyFilter();
    show(select);
}

void ConnectorPartsPage::applyFilter()
{
    for (int row = 0; row < m_list->count(); ++row) {
        const ConnectorPart &p = m_parts[size_t(row)];
        m_list->item(row)->setHidden(!matchesFilter(m_filter->text(),
                                                    {p.partNumber, p.family, p.manufacturer, p.description}));
    }
}

void ConnectorPartsPage::show(int index)
{
    m_current = index >= 0 && index < int(m_parts.size()) ? index : -1;
    m_form->setEnabled(m_current >= 0);
    const ConnectorPart part = m_current >= 0 ? m_parts[size_t(m_current)] : ConnectorPart{};
    m_partNumber->setText(part.partNumber);
    m_manufacturer->setText(part.manufacturer);
    m_family->setText(part.family);
    m_description->setText(part.description);
    m_gender->setCurrentIndex(m_gender->findData(int(part.gender)));
    m_cavities->setText(compressPinLabels(part.cavityLabels));
    m_cavitySizes->setText(cavitySizesText(part));
    m_terminals->setText(joinList(part.terminals));
    m_seals->setText(joinList(part.seals));
    m_plugs->setText(joinList(part.plugs));
    m_accessories->setText(housingAccessoriesText(part.accessories));
    m_viewImage = part.viewImage;
    showImage();
}

bool ConnectorPartsPage::storeCurrent(QString *error)
{
    if (m_current < 0)
        return true;
    ConnectorPart &part = m_parts[size_t(m_current)];
    const QString partNumber = m_partNumber->text().trimmed();
    if (partNumber.isEmpty()) {
        *error = tr("A connector housing needs a part number.");
        return false;
    }
    QString patternError;
    const auto labels = expandPinPattern(m_cavities->text(), 1, false, &patternError);
    if (!labels) {
        *error = tr("%1: cavities: %2").arg(partNumber, patternError);
        return false;
    }
    const auto sizes = parseCavitySizes(m_cavitySizes->text(), *labels, &patternError);
    if (!sizes) {
        *error = tr("%1: contact sizes: %2").arg(partNumber, patternError);
        return false;
    }
    const auto accessories = parseHousingAccessories(m_accessories->text(), &patternError);
    if (!accessories) {
        *error = tr("%1: accessories: %2").arg(partNumber, patternError);
        return false;
    }
    part.partNumber = partNumber;
    part.manufacturer = m_manufacturer->text().trimmed();
    part.family = m_family->text().trimmed();
    part.description = m_description->text().trimmed();
    part.gender = Gender(m_gender->currentData().toInt());
    part.cavityLabels = *labels;
    part.cavitySizes = *sizes;
    part.terminals = splitList(m_terminals->text());
    part.seals = splitList(m_seals->text());
    part.plugs = splitList(m_plugs->text());
    part.accessories = *accessories;
    part.viewImage = m_viewImage;
    return true;
}

bool ConnectorPartsPage::store(std::vector<ConnectorPart> *parts, QString *error)
{
    if (!storeCurrent(error))
        return false;
    QSet<QString> seen;
    for (const ConnectorPart &p : m_parts) {
        if (seen.contains(p.partNumber)) {
            *error = tr("Connector part number %1 is listed twice.").arg(p.partNumber);
            return false;
        }
        seen.insert(p.partNumber);
    }
    *parts = m_parts;
    return true;
}

// ---- PinPartsPage -----------------------------------------------------------------

PinPartsPage::PinPartsPage(QWidget *parent)
    : QWidget(parent)
    , m_filter(new QLineEdit(this))
    , m_table(new QTableWidget(0, ColumnCount, this))
{
    m_filter->setPlaceholderText(tr("Filter by part number, maker, description..."));
    m_filter->setClearButtonEnabled(true);
    m_filter->setAccessibleName(tr("Filter terminals, seals and plugs"));
    m_table->setAccessibleName(tr("Terminals, seals and plugs"));
    m_table->setHorizontalHeaderLabels({tr("Kind"), tr("Part number"), tr("Manufacturer"), tr("Description"),
                                        tr("Contact size"), tr("Wire from"), tr("Wire to"),
                                        tr("Insulation Ø min (mm)"), tr("Insulation Ø max (mm)"), tr("Crimper"),
                                        tr("Locator"), tr("Extraction tool"), tr("Insertion tool"), QString()});
    for (int column : {Crimper, Locator, Extraction, Insertion})
        m_table->horizontalHeaderItem(column)->setToolTip(
            tr("Tools for the part, as your shop names them. They print as Suggested Tooling in the build package."));
    m_table->horizontalHeaderItem(ContactSize)->setToolTip(
        tr("Contact (cavity) size the part is made for, e.g. \"16\" or \"22D\", for housings that mix sizes. "
           "A part that fits several sizes lists them all, e.g. \"12, 16\". "
           "Leave empty if it fits any cavity of its housings."));
    m_table->horizontalHeaderItem(WireMin)->setToolTip(
        tr("Smallest and largest conductor the terminal takes, e.g. \"20 AWG\" and \"16 AWG\", or "
           "\"0.5 mm²\". A number without a unit is AWG. A part rated in both units takes both, "
           "e.g. \"20 AWG / 0.5 mm²\": metric wire is then checked against the mm² rating."));
    m_table->horizontalHeaderItem(WireMax)->setToolTip(m_table->horizontalHeaderItem(WireMin)->toolTip());
    m_table->horizontalHeaderItem(InsulationMin)->setToolTip(tr("Insulation outer diameter range the "
                                                                "terminal or seal takes."));
    m_table->horizontalHeader()->setSectionResizeMode(Description, QHeaderView::Stretch);
    m_table->verticalHeader()->hide();
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    // Keys follow the Column enum.
    TableColumns *columns = TableColumns::install(
        m_table, u"library/pinParts"_s,
        {u"kind"_s, u"partNumber"_s, u"manufacturer"_s, u"description"_s, u"contactSize"_s, u"wireFrom"_s,
         u"wireTo"_s, u"insulationMin"_s, u"insulationMax"_s, u"crimper"_s, u"locator"_s,
         u"extraction"_s, u"insertion"_s, u"approximate"_s});
    columns->setMenuName(Approximate, tr("Approximate"));
    sortOnHeaderClick(m_table);

    auto *add = new QPushButton(tr("Add"), this);
    auto *remove = new QPushButton(tr("Remove"), this);
    auto *buttons = new QHBoxLayout;
    buttons->addWidget(add);
    buttons->addWidget(remove);
    buttons->addStretch();
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_filter);
    layout->addWidget(m_table, 1);
    layout->addLayout(buttons);

    connect(m_filter, &QLineEdit::textChanged, this, &PinPartsPage::applyFilter);
    connect(add, &QPushButton::clicked, this, [this] {
        m_filter->clear();
        PinPart part;
        part.partNumber = tr("NEW-PART");
        addRow(part, -1);
        m_table->setCurrentCell(m_table->rowCount() - 1, PartNumber);
        m_table->scrollToBottom();
        m_table->editItem(m_table->item(m_table->rowCount() - 1, PartNumber));
    });
    connect(remove, &QPushButton::clicked, this, [this] {
        QList<int> rows;
        for (const QModelIndex &index : m_table->selectionModel()->selectedRows())
            rows << index.row();
        std::sort(rows.begin(), rows.end(), std::greater<>());
        for (int row : rows)
            m_table->removeRow(row);
    });
}

void PinPartsPage::load(const std::vector<PinPart> &parts)
{
    m_loaded = parts;
    m_table->setRowCount(0);
    for (size_t i = 0; i < m_loaded.size(); ++i)
        addRow(m_loaded[i], int(i));
    applyFilter();
    m_table->resizeColumnsToContents();
    m_table->resizeRowsToContents();
    TableColumns::find(m_table)->applyWidths();
}

void PinPartsPage::addRow(const PinPart &p, int loaded)
{
    const int row = m_table->rowCount();
    m_table->insertRow(row);
    auto *kind = new QComboBox;
    for (PinPartKind k : {PinPartKind::Terminal, PinPartKind::Seal, PinPartKind::Plug})
        kind->addItem(pinPartKindName(k), int(k));
    kind->setCurrentIndex(kind->findData(int(p.kind)));
    // Under the drop-down, the kind's name for sorting by the Kind column, kept in step.
    auto *kindName = new QTableWidgetItem(kind->currentText());
    kindName->setFlags(Qt::ItemIsEnabled);
    m_table->setItem(row, Kind, kindName);
    connect(kind, &QComboBox::currentTextChanged, m_table, [kindName](const QString &text) { kindName->setText(text); });
    m_table->setCellWidget(row, Kind, kind);
    auto *partNumber = new QTableWidgetItem(p.partNumber);
    partNumber->setData(Qt::UserRole, loaded);
    m_table->setItem(row, PartNumber, partNumber);
    m_table->setItem(row, Manufacturer, new QTableWidgetItem(p.manufacturer));
    m_table->setItem(row, Description, new QTableWidgetItem(p.description));
    m_table->setItem(row, ContactSize, new QTableWidgetItem(p.contactSize));
    m_table->setItem(row, WireMin, new QTableWidgetItem(wireRatingText(p.wireMin, p.wireMinMm2)));
    m_table->setItem(row, WireMax, new QTableWidgetItem(wireRatingText(p.wireMax, p.wireMaxMm2)));
    m_table->setItem(row, InsulationMin, new QTableWidgetItem(number(p.insulationMinMm)));
    m_table->setItem(row, InsulationMax, new QTableWidgetItem(number(p.insulationMaxMm)));
    m_table->setItem(row, Crimper, new QTableWidgetItem(p.tools.crimper));
    m_table->setItem(row, Locator, new QTableWidgetItem(p.tools.locator));
    m_table->setItem(row, Extraction, new QTableWidgetItem(p.tools.extraction));
    m_table->setItem(row, Insertion, new QTableWidgetItem(p.tools.insertion));
    auto *approx = new QTableWidgetItem(p.approximate ? tr("approx.") : QString());
    approx->setFlags(Qt::ItemIsEnabled);
    m_table->setItem(row, Approximate, approx);
}

void PinPartsPage::applyFilter()
{
    for (int row = 0; row < m_table->rowCount(); ++row) {
        QStringList fields;
        for (int column : {PartNumber, Manufacturer, Description})
            fields << m_table->item(row, column)->text();
        fields << static_cast<QComboBox *>(m_table->cellWidget(row, Kind))->currentText();
        m_table->setRowHidden(row, !matchesFilter(m_filter->text(), fields));
    }
}

bool PinPartsPage::store(std::vector<PinPart> *parts, QString *error)
{
    std::vector<std::pair<int, PinPart>> result; // (loaded index, part)
    QSet<QString> seen;
    for (int row = 0; row < m_table->rowCount(); ++row) {
        auto text = [&](int column) { return m_table->item(row, column)->text().trimmed(); };
        const int loaded = m_table->item(row, PartNumber)->data(Qt::UserRole).toInt();
        PinPart p;
        if (loaded >= 0 && loaded < int(m_loaded.size())) {
            p.extra = m_loaded[size_t(loaded)].extra;
            p.approximate = m_loaded[size_t(loaded)].approximate;
        }
        p.kind = PinPartKind(static_cast<QComboBox *>(m_table->cellWidget(row, Kind))->currentData().toInt());
        p.partNumber = text(PartNumber);
        p.manufacturer = text(Manufacturer);
        p.description = text(Description);
        p.contactSize = text(ContactSize);
        p.tools = {text(Crimper), text(Locator), text(Extraction), text(Insertion)};
        if (p.partNumber.isEmpty()) {
            *error = tr("Terminals, seals and plugs, row %1: enter a part number.").arg(row + 1);
            return false;
        }
        const QString key = QString::number(int(p.kind)) + u'/' + p.partNumber;
        if (seen.contains(key)) {
            *error = tr("%1 %2 is listed twice.").arg(pinPartKindName(p.kind), p.partNumber);
            return false;
        }
        seen.insert(key);
        for (const auto &[column, gauge, mm2] :
             {std::tuple{WireMin, &p.wireMin, &p.wireMinMm2}, std::tuple{WireMax, &p.wireMax, &p.wireMaxMm2}}) {
            if (!parseWireRating(text(column), gauge, mm2)) {
                *error = tr("%1: \"%2\" is not a wire size such as 18 AWG, 0.75 mm² or 16 AWG / 1.5 mm².")
                             .arg(p.partNumber, text(column));
                return false;
            }
        }
        bool okMin = false, okMax = false;
        p.insulationMinMm = parseOptionalNumber(text(InsulationMin), &okMin);
        p.insulationMaxMm = parseOptionalNumber(text(InsulationMax), &okMax);
        if (!okMin || !okMax) {
            *error = tr("%1: insulation diameters must be positive numbers in millimeters.").arg(p.partNumber);
            return false;
        }
        result.emplace_back(loaded, std::move(p));
    }
    // In the library's order, whatever the rows are sorted by; added parts after, as listed.
    std::stable_sort(result.begin(), result.end(), [](const auto &a, const auto &b) {
        return (a.first < 0 ? INT_MAX : a.first) < (b.first < 0 ? INT_MAX : b.first);
    });
    parts->clear();
    for (auto &[loaded, p] : result)
        parts->push_back(std::move(p));
    return true;
}

} // namespace tbh::app

namespace tbh::app {

using namespace Qt::StringLiterals;

// ---- BootPartsPage ----------------------------------------------------------------

namespace {

QString bootKindName(BootKind kind)
{
    switch (kind) {
    case BootKind::Angle45:
        return BootPartsPage::tr("45-degree");
    case BootKind::Angle90:
        return BootPartsPage::tr("90-degree");
    case BootKind::TBreakout:
        return BootPartsPage::tr("T breakout");
    case BootKind::YBreakout:
        return BootPartsPage::tr("Y breakout");
    case BootKind::MultiLeg:
        return BootPartsPage::tr("Multi-leg breakout");
    case BootKind::Inline:
        return BootPartsPage::tr("Inline transition");
    case BootKind::Straight:
        break;
    }
    return BootPartsPage::tr("Straight");
}

} // namespace

BootPartsPage::BootPartsPage(QWidget *parent)
    : QWidget(parent)
    , m_filter(new QLineEdit(this))
    , m_list(new QListWidget(this))
    , m_form(new QWidget(this))
    , m_partNumber(new QLineEdit(m_form))
    , m_manufacturer(new QLineEdit(m_form))
    , m_family(new QLineEdit(m_form))
    , m_description(new QLineEdit(m_form))
    , m_kind(new QComboBox(m_form))
    , m_material(new QLineEdit(m_form))
    , m_adhesive(new QLineEdit(m_form))
    , m_openings(new QTableWidget(0, 3, m_form))
    , m_connectors(new QLineEdit(m_form))
    , m_message(new QLabel(m_form))
{
    m_filter->setPlaceholderText(tr("Filter by part number, family, maker..."));
    m_filter->setClearButtonEnabled(true);
    m_filter->setAccessibleName(tr("Filter boots"));
    m_list->setAccessibleName(tr("Boots"));
    for (BootKind kind : {BootKind::Straight, BootKind::Angle45, BootKind::Angle90, BootKind::TBreakout,
                          BootKind::YBreakout, BootKind::MultiLeg, BootKind::Inline})
        m_kind->addItem(bootKindName(kind), int(kind));
    m_partNumber->setAccessibleName(tr("Boot part number"));
    m_manufacturer->setAccessibleName(tr("Boot manufacturer"));
    m_family->setAccessibleName(tr("Boot family"));
    m_description->setAccessibleName(tr("Boot description"));
    m_kind->setAccessibleName(tr("Boot shape"));
    m_material->setAccessibleName(tr("Boot material"));
    m_adhesive->setAccessibleName(tr("Boot adhesive"));
    m_adhesive->setPlaceholderText(tr("e.g. none, pre-coated"));
    m_openings->setAccessibleName(tr("Boot openings"));
    m_openings->setHorizontalHeaderLabels({tr("Opening"), tr("Expanded Ø (mm)"), tr("Recovered Ø (mm)")});
    m_openings->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_openings->verticalHeader()->hide();
    m_openings->setToolTip(tr("Inside diameters as supplied (expanded) and fully shrunk (recovered). "
                              "For a connector boot the first opening goes on the connector and the "
                              "last one grips the wires."));
    m_connectors->setAccessibleName(tr("Connectors the boot fits"));
    m_connectors->setToolTip(tr("Connector housing part numbers the boot is made for, separated by commas."));
    m_message->setWordWrap(true);

    auto *add = new QPushButton(tr("Add"), this);
    auto *duplicate = new QPushButton(tr("Duplicate"), this);
    auto *remove = new QPushButton(tr("Remove"), this);
    auto *left = new QWidget(this);
    auto *leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->addWidget(m_filter);
    leftLayout->addWidget(m_list, 1);
    auto *buttons = new QHBoxLayout;
    buttons->addWidget(add);
    buttons->addWidget(duplicate);
    buttons->addWidget(remove);
    leftLayout->addLayout(buttons);

    auto *addOpening = new QPushButton(tr("Add Opening"), m_form);
    auto *removeOpening = new QPushButton(tr("Remove Opening"), m_form);
    auto *openingButtons = new QHBoxLayout;
    openingButtons->addWidget(addOpening);
    openingButtons->addWidget(removeOpening);
    openingButtons->addStretch();
    auto *form = new QFormLayout;
    form->addRow(tr("Part number:"), m_partNumber);
    form->addRow(tr("Manufacturer:"), m_manufacturer);
    form->addRow(tr("Family:"), m_family);
    form->addRow(tr("Description:"), m_description);
    form->addRow(tr("Shape:"), m_kind);
    form->addRow(tr("Material:"), m_material);
    form->addRow(tr("Adhesive:"), m_adhesive);
    form->addRow(tr("Fits connectors:"), m_connectors);
    auto *formLayout = new QVBoxLayout(m_form);
    formLayout->setContentsMargins(0, 0, 0, 0);
    formLayout->addLayout(form);
    formLayout->addWidget(m_openings, 1);
    formLayout->addLayout(openingButtons);
    formLayout->addWidget(m_message);

    auto *splitter = new QSplitter(this);
    splitter->addWidget(left);
    splitter->addWidget(m_form);
    splitter->setSizes({320, 460});
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(splitter);

    connect(m_filter, &QLineEdit::textChanged, this, &BootPartsPage::applyFilter);
    connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) {
        QString error;
        if (!storeCurrent(&error)) {
            const QSignalBlocker blocker(m_list);
            m_list->setCurrentRow(m_current);
            m_message->setText(error);
            return;
        }
        show(row);
    });
    connect(m_kind, &QComboBox::activated, this, &BootPartsPage::fitOpeningRows);
    connect(addOpening, &QPushButton::clicked, this, [this] {
        addOpeningRow(BootOpening{QString(QChar(u'A' + m_openings->rowCount() % 26)), {}, {}});
    });
    connect(removeOpening, &QPushButton::clicked, this, [this] {
        if (m_openings->currentRow() >= 0)
            m_openings->removeRow(m_openings->currentRow());
    });
    connect(add, &QPushButton::clicked, this, [this] {
        BootPart part;
        part.partNumber = tr("NEW-BOOT");
        part.openings = {BootOpening{u"A"_s, {}, {}}, BootOpening{u"B"_s, {}, {}}};
        addPart(part);
    });
    connect(duplicate, &QPushButton::clicked, this, [this] {
        QString error;
        if (m_current < 0 || !storeCurrent(&error))
            return;
        BootPart copy = m_parts[size_t(m_current)];
        copy.partNumber += tr(" (copy)");
        copy.approximate = false;
        addPart(copy);
    });
    connect(remove, &QPushButton::clicked, this, [this] {
        if (m_current < 0)
            return;
        m_parts.erase(m_parts.begin() + m_current);
        m_current = -1;
        reloadList(-1);
    });
    show(-1);
}

void BootPartsPage::addOpeningRow(const BootOpening &opening)
{
    const int row = m_openings->rowCount();
    m_openings->insertRow(row);
    m_openings->setItem(row, 0, new QTableWidgetItem(opening.label));
    m_openings->setItem(row, 1, new QTableWidgetItem(number(opening.expandedMm)));
    m_openings->setItem(row, 2, new QTableWidgetItem(number(opening.recoveredMm)));
}

void BootPartsPage::fitOpeningRows()
{
    bool exact = true;
    const int count = bootOpeningCount(BootKind(m_kind->currentData().toInt()), &exact);
    while (m_openings->rowCount() < count)
        addOpeningRow(BootOpening{QString(QChar(u'A' + m_openings->rowCount() % 26)), {}, {}});
    while (exact && m_openings->rowCount() > count)
        m_openings->removeRow(m_openings->rowCount() - 1);
}

void BootPartsPage::addPart(BootPart part)
{
    QString error;
    if (!storeCurrent(&error)) {
        m_message->setText(error);
        return;
    }
    m_filter->clear();
    m_parts.push_back(std::move(part));
    m_current = -1;
    reloadList(int(m_parts.size()) - 1);
    m_partNumber->setFocus();
    m_partNumber->selectAll();
}

void BootPartsPage::load(const std::vector<BootPart> &parts)
{
    m_parts = parts;
    m_current = -1;
    reloadList(m_parts.empty() ? -1 : 0);
}

void BootPartsPage::reloadList(int select)
{
    {
        const QSignalBlocker blocker(m_list);
        m_list->clear();
        for (const BootPart &p : m_parts) {
            QString text = p.partNumber + u" — "_s + bootKindName(p.kind);
            if (!p.family.isEmpty())
                text += u", "_s + p.family;
            if (p.approximate)
                text = tr("%1 (approx.)").arg(text);
            m_list->addItem(text);
        }
        m_list->setCurrentRow(select);
    }
    applyFilter();
    show(select);
}

void BootPartsPage::applyFilter()
{
    for (int row = 0; row < m_list->count(); ++row) {
        const BootPart &p = m_parts[size_t(row)];
        m_list->item(row)->setHidden(!matchesFilter(
            m_filter->text(), {p.partNumber, p.family, p.manufacturer, p.description, bootKindName(p.kind)}));
    }
}

void BootPartsPage::show(int index)
{
    m_current = index >= 0 && index < int(m_parts.size()) ? index : -1;
    m_form->setEnabled(m_current >= 0);
    m_message->clear();
    const BootPart part = m_current >= 0 ? m_parts[size_t(m_current)] : BootPart{};
    m_partNumber->setText(part.partNumber);
    m_manufacturer->setText(part.manufacturer);
    m_family->setText(part.family);
    m_description->setText(part.description);
    m_kind->setCurrentIndex(m_kind->findData(int(part.kind)));
    m_material->setText(part.material);
    m_adhesive->setText(part.adhesive);
    m_connectors->setText(joinList(part.connectors));
    m_openings->setRowCount(0);
    for (const BootOpening &opening : part.openings)
        addOpeningRow(opening);
}

bool BootPartsPage::storeCurrent(QString *error)
{
    if (m_current < 0)
        return true;
    BootPart edited = m_parts[size_t(m_current)];
    edited.partNumber = m_partNumber->text().trimmed();
    edited.manufacturer = m_manufacturer->text().trimmed();
    edited.family = m_family->text().trimmed();
    edited.description = m_description->text().trimmed();
    edited.kind = BootKind(m_kind->currentData().toInt());
    edited.material = m_material->text().trimmed();
    edited.adhesive = m_adhesive->text().trimmed();
    edited.connectors = splitList(m_connectors->text());
    edited.openings.clear();
    for (int row = 0; row < m_openings->rowCount(); ++row) {
        auto text = [&](int column) {
            const QTableWidgetItem *item = m_openings->item(row, column);
            return item ? item->text() : QString();
        };
        BootOpening opening;
        opening.label = text(0).trimmed();
        bool expandedOk = true, recoveredOk = true;
        opening.expandedMm = parseOptionalNumber(text(1), &expandedOk);
        opening.recoveredMm = parseOptionalNumber(text(2), &recoveredOk);
        if (!expandedOk || !recoveredOk) {
            *error = tr("Boot %1, opening %2: diameters must be positive numbers in millimeters.")
                         .arg(edited.partNumber, opening.label);
            return false;
        }
        edited.openings.push_back(opening);
    }
    if (const QString problem = bootPartProblem(edited); !problem.isEmpty()) {
        *error = problem;
        return false;
    }
    m_parts[size_t(m_current)] = edited;
    return true;
}

bool BootPartsPage::store(std::vector<BootPart> *parts, QString *error)
{
    if (!storeCurrent(error))
        return false;
    QSet<QString> seen;
    for (const BootPart &p : m_parts) {
        if (seen.contains(p.partNumber)) {
            *error = tr("Boot part number %1 is listed twice.").arg(p.partNumber);
            return false;
        }
        seen.insert(p.partNumber);
    }
    *parts = m_parts;
    return true;
}

// ---- IdentPartsPage ---------------------------------------------------------------

IdentPartsPage::IdentPartsPage(QWidget *parent)
    : QWidget(parent)
    , m_filter(new QLineEdit(this))
    , m_table(new QTableWidget(0, ColumnCount, this))
{
    auto *notice = new QLabel(tr("Ident markers are small colored heat shrink sleeves that spell a wire's circuit "
                                 "number, one color for each digit. The first marker listed for a digit that takes "
                                 "the wire is used. A digit without one shows its usual color (MIL-STD-681) and no "
                                 "part number."),
                              this);
    notice->setWordWrap(true);
    m_filter->setPlaceholderText(tr("Filter by part number, family, maker..."));
    m_filter->setClearButtonEnabled(true);
    m_filter->setAccessibleName(tr("Filter ident markers"));
    m_table->setObjectName(u"identParts"_s);
    m_table->setAccessibleName(tr("Ident markers"));
    m_table->setHorizontalHeaderLabels({tr("Digit"), tr("Part number"), tr("Manufacturer"), tr("Family"),
                                        tr("Description"), tr("Color"), tr("Size"), tr("Wire Ø min (mm)"),
                                        tr("Wire Ø max (mm)"), QString()});
    m_table->horizontalHeaderItem(Color)->setToolTip(tr("Color code such as RED, or #rrggbb. Empty: the usual color "
                                                        "of the digit."));
    for (int column : {WireMin, WireMax})
        m_table->horizontalHeaderItem(column)->setToolTip(tr("Insulation outer diameters the marker goes on. Empty: "
                                                             "no limit."));
    m_table->horizontalHeader()->setSectionResizeMode(Description, QHeaderView::Stretch);
    m_table->verticalHeader()->hide();
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setItemDelegateForColumn(Color, new WireColorDelegate(this));
    TableColumns *columns = TableColumns::install(
        m_table, u"library/identParts"_s,
        {u"digit"_s, u"partNumber"_s, u"manufacturer"_s, u"family"_s, u"description"_s, u"color"_s, u"size"_s,
         u"wireMin"_s, u"wireMax"_s, u"approximate"_s});
    columns->setMenuName(Approximate, tr("Approximate"));
    sortOnHeaderClick(m_table);

    auto *add = new QPushButton(tr("Add"), this);
    auto *set = new QPushButton(tr("Add Set 0-9"), this);
    set->setObjectName(u"addIdentSet"_s);
    set->setToolTip(tr("Add ten markers, one for each digit, with the maker, family, size and wire range of the "
                       "selected one. Then type their part numbers."));
    auto *remove = new QPushButton(tr("Remove"), this);
    auto *buttons = new QHBoxLayout;
    buttons->addWidget(add);
    buttons->addWidget(set);
    buttons->addWidget(remove);
    buttons->addStretch();
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(notice);
    layout->addWidget(m_filter);
    layout->addWidget(m_table, 1);
    layout->addLayout(buttons);

    connect(m_filter, &QLineEdit::textChanged, this, &IdentPartsPage::applyFilter);
    // The swatch beside a color follows what is typed.
    connect(m_table, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
        if (item->column() != Color || item->data(kWireBaseColorRole).toString() == item->text().trimmed())
            return;
        item->setData(kWireBaseColorRole, item->text().trimmed());
    });
    connect(add, &QPushButton::clicked, this, [this] {
        m_filter->clear();
        IdentPart part;
        part.partNumber = tr("NEW-IDENT");
        part.color = calc::defaultIdentColor(0);
        addRow(part, -1);
        m_table->setCurrentCell(m_table->rowCount() - 1, PartNumber);
        m_table->scrollToBottom();
        m_table->editItem(m_table->item(m_table->rowCount() - 1, PartNumber));
    });
    connect(set, &QPushButton::clicked, this, &IdentPartsPage::addSet);
    connect(remove, &QPushButton::clicked, this, [this] {
        QList<int> rows;
        for (const QModelIndex &index : m_table->selectionModel()->selectedRows())
            rows << index.row();
        std::sort(rows.begin(), rows.end(), std::greater<>());
        for (int row : rows)
            m_table->removeRow(row);
    });
}

void IdentPartsPage::addSet()
{
    m_filter->clear();
    const int from = m_table->currentRow();
    auto copy = [&](int column) { return from < 0 ? QString() : m_table->item(from, column)->text(); };
    const QStringList copied{copy(Manufacturer), copy(Family), copy(Size), copy(WireMin), copy(WireMax)};
    const int first = m_table->rowCount();
    for (int digit = 0; digit <= 9; ++digit) {
        IdentPart part;
        part.digit = digit;
        part.partNumber = tr("NEW-IDENT-%1").arg(digit);
        part.color = calc::defaultIdentColor(digit);
        part.manufacturer = copied[0];
        part.family = copied[1];
        part.size = copied[2];
        addRow(part, -1);
        m_table->item(m_table->rowCount() - 1, WireMin)->setText(copied[3]);
        m_table->item(m_table->rowCount() - 1, WireMax)->setText(copied[4]);
    }
    // Room for the swatches and codes; never narrower than the user set it.
    m_table->setColumnWidth(Color, std::max(m_table->columnWidth(Color), m_table->fontMetrics().horizontalAdvance(u'M') * 7));
    m_table->setCurrentCell(first, PartNumber);
    m_table->scrollToBottom();
}

void IdentPartsPage::load(const std::vector<IdentPart> &parts)
{
    m_loaded = parts;
    m_table->setRowCount(0);
    for (size_t i = 0; i < m_loaded.size(); ++i)
        addRow(m_loaded[i], int(i));
    applyFilter();
    m_table->resizeColumnsToContents();
    m_table->resizeRowsToContents();
    TableColumns::find(m_table)->applyWidths();
}

void IdentPartsPage::addRow(const IdentPart &p, int loaded)
{
    const int row = m_table->rowCount();
    m_table->insertRow(row);
    m_table->setItem(row, Digit, new QTableWidgetItem(QString::number(p.digit)));
    auto *partNumber = new QTableWidgetItem(p.partNumber);
    partNumber->setData(Qt::UserRole, loaded);
    m_table->setItem(row, PartNumber, partNumber);
    m_table->setItem(row, Manufacturer, new QTableWidgetItem(p.manufacturer));
    m_table->setItem(row, Family, new QTableWidgetItem(p.family));
    m_table->setItem(row, Description, new QTableWidgetItem(p.description));
    auto *color = new QTableWidgetItem(p.color);
    color->setData(kWireBaseColorRole, p.color);
    m_table->setItem(row, Color, color);
    m_table->setItem(row, Size, new QTableWidgetItem(p.size));
    m_table->setItem(row, WireMin, new QTableWidgetItem(number(p.wireMinMm)));
    m_table->setItem(row, WireMax, new QTableWidgetItem(number(p.wireMaxMm)));
    auto *approx = new QTableWidgetItem(p.approximate ? tr("approx.") : QString());
    approx->setFlags(Qt::ItemIsEnabled);
    m_table->setItem(row, Approximate, approx);
}

void IdentPartsPage::applyFilter()
{
    for (int row = 0; row < m_table->rowCount(); ++row) {
        QStringList fields;
        for (int column : {PartNumber, Manufacturer, Family, Description, Color, Size})
            fields << m_table->item(row, column)->text();
        m_table->setRowHidden(row, !matchesFilter(m_filter->text(), fields));
    }
}

bool IdentPartsPage::store(std::vector<IdentPart> *parts, QString *error)
{
    std::vector<std::pair<int, IdentPart>> result; // (loaded index, part)
    QSet<QString> seen;
    for (int row = 0; row < m_table->rowCount(); ++row) {
        auto text = [&](int column) { return m_table->item(row, column)->text().trimmed(); };
        const int loaded = m_table->item(row, PartNumber)->data(Qt::UserRole).toInt();
        IdentPart p;
        if (loaded >= 0 && loaded < int(m_loaded.size())) {
            p.extra = m_loaded[size_t(loaded)].extra;
            p.approximate = m_loaded[size_t(loaded)].approximate;
        }
        p.partNumber = text(PartNumber);
        p.manufacturer = text(Manufacturer);
        p.family = text(Family);
        p.description = text(Description);
        p.color = text(Color);
        p.size = text(Size);
        bool ok = false;
        p.digit = text(Digit).toInt(&ok);
        if (!ok)
            p.digit = -1; // refused below
        if (!p.color.isEmpty() && !wireColor(p.color).isValid()) {
            *error = tr("Ident marker %1: \"%2\" is not a color code such as RED, or #rrggbb.").arg(p.partNumber, p.color);
            return false;
        }
        bool okMin = false, okMax = false;
        p.wireMinMm = parseOptionalNumber(text(WireMin), &okMin);
        p.wireMaxMm = parseOptionalNumber(text(WireMax), &okMax);
        if (!okMin || !okMax) {
            *error = tr("Ident marker %1: diameters must be positive numbers in millimeters.").arg(p.partNumber);
            return false;
        }
        if (const QString problem = identPartProblem(p); !problem.isEmpty()) {
            *error = problem;
            return false;
        }
        const QString key = QString::number(p.digit) + u'/' + p.partNumber;
        if (seen.contains(key)) {
            *error = tr("Ident marker %1 is listed twice for digit %2.").arg(p.partNumber).arg(p.digit);
            return false;
        }
        seen.insert(key);
        result.emplace_back(loaded, std::move(p));
    }
    // In the library's order, whatever the rows are sorted by; added parts after, as listed.
    std::stable_sort(result.begin(), result.end(), [](const auto &a, const auto &b) {
        return (a.first < 0 ? INT_MAX : a.first) < (b.first < 0 ? INT_MAX : b.first);
    });
    parts->clear();
    for (auto &[loaded, p] : result)
        parts->push_back(std::move(p));
    return true;
}

} // namespace tbh::app
