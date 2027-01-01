// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/PricesPage.h"

#include "Preferences.h"
#include "bom/Cost.h"
#include "model/Library.h"
#include "ui/Format.h"
#include "ui/LibraryPartsPages.h"
#include "ui/TableColumns.h"

#include <QCheckBox>
#include <QDate>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QSet>
#include <QTableWidget>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

namespace tbh::app {

namespace {
constexpr int kKindRole = Qt::UserRole;
constexpr int kKeyRole = Qt::UserRole + 1;

bool perLength(PriceKind kind)
{
    return kind == PriceKind::Wire || kind == PriceKind::Cable || kind == PriceKind::Sleeving;
}
} // namespace

bool readPrice(const QString &text, std::optional<double> *price)
{
    price->reset();
    if (text.trimmed().isEmpty())
        return true;
    // As this computer writes numbers first ("1.234" is a thousand in German), then as files do.
    bool ok = false;
    const double value = QLocale().toDouble(text.trimmed(), &ok);
    *price = ok && value >= 0 ? std::optional(value) : bom::parsePrice(text);
    return price->has_value();
}

PricesPage::PricesPage(QWidget *parent)
    : QWidget(parent)
    , m_filter(new QLineEdit(this))
    , m_blankOnly(new QCheckBox(tr("Only parts without a price"), this))
    , m_table(new QTableWidget(0, ColumnCount, this))
{
    auto *notice = new QLabel(tr("What parts cost you, for the BOM's Cost tab. Leave blank what you do not know. Prices are "
                                 "kept in this library only, never in a harness file. They go out of date: check the "
                                 "supplier before you quote."),
                              this);
    notice->setWordWrap(true);
    m_filter->setPlaceholderText(tr("Filter by part number or description..."));
    m_filter->setClearButtonEnabled(true);
    m_filter->setAccessibleName(tr("Filter prices"));
    m_table->setObjectName(u"prices"_s);
    m_table->setAccessibleName(tr("Prices"));
    m_table->setHorizontalHeaderLabels({tr("Type"), tr("Part"), tr("Description"),
                                        tr("Price"), tr("Per"),
                                        tr("Min. quantity"), tr("Price from")});
    m_table->horizontalHeaderItem(MinQuantity)->setToolTip(tr("The price is for buying at least this many"));
    m_table->horizontalHeaderItem(Date)->setToolTip(tr("When the price was typed or imported"));
    m_table->verticalHeader()->hide();
    TableColumns::install(m_table, u"library/prices"_s,
                          {u"type"_s, u"part"_s, u"description"_s, u"price"_s, u"per"_s, u"minQuantity"_s, u"date"_s});
    sortOnHeaderClick(m_table);

    auto *top = new QHBoxLayout;
    top->addWidget(m_filter, 1);
    top->addWidget(m_blankOnly);
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(notice);
    layout->addLayout(top);
    layout->addWidget(m_table, 1);
    connect(m_filter, &QLineEdit::textChanged, this, &PricesPage::applyFilter);
    connect(m_blankOnly, &QCheckBox::toggled, this, &PricesPage::applyFilter);
    connect(m_table, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
        if (!m_filling && (item->column() == Price || item->column() == MinQuantity))
            commit(item->row(), item->column());
    });
}

void PricesPage::load(const Library &library)
{
    m_library = library;
    m_filling = true;
    const QString currency = preferences::currency();
    m_table->horizontalHeaderItem(Price)->setText(currency.isEmpty() ? tr("Price") : tr("Price (%1)").arg(currency));
    m_table->horizontalHeader()->setSortIndicator(-1, Qt::AscendingOrder);
    m_table->setRowCount(0);
    QSet<QString> listed; // part numbers: one price each, whatever it is used as
    auto part = [&](const QString &number, const QString &kind, const QString &description) {
        if (number.isEmpty() || listed.contains(number))
            return;
        listed.insert(number);
        addRow(PriceKind::Part, number, kind, number, description);
    };
    for (const ConnectorPart &p : library.connectorParts) {
        part(p.partNumber, tr("Connector"), p.description);
        for (const HousingAccessory &a : p.accessories)
            part(a.partNumber, tr("Accessory"), a.name);
    }
    for (const PinPart &p : library.pinParts)
        part(p.partNumber,
             p.kind == PinPartKind::Terminal ? tr("Terminal") : p.kind == PinPartKind::Seal ? tr("Seal") : tr("Plug"),
             p.description);
    for (const BootPart &p : library.bootParts)
        part(p.partNumber, tr("Boot"), p.description);
    for (const IdentPart &p : library.identParts)
        part(p.partNumber, tr("Ident marker"), p.description);
    for (const SplicePart &p : library.spliceParts)
        part(p.partNumber, tr("Splice"), p.description);
    QSet<QString> lengths;
    for (const WireType &t : library.wireTypes)
        for (const WireOuterDiameter &od : t.outerDiameters) {
            const QString key = wirePriceKey(t.id, od.gauge);
            lengths.insert(key);
            addRow(PriceKind::Wire, key, tr("Wire"), u"%1 %2"_s.arg(key.section(u'|', -1), t.name), {});
        }
    for (const Sleeving &s : library.sleevings) {
        lengths.insert(s.id);
        addRow(PriceKind::Sleeving, s.id, tr("Sleeving"), (s.family + u' ' + s.sizeLabel).trimmed(), {});
    }
    for (const CoaxPart &p : library.coaxParts) {
        lengths.insert(p.partNumber);
        addRow(PriceKind::Cable, p.partNumber, tr("Coax"), p.partNumber, p.description);
    }
    // Priced on the BOM, but not a library entry.
    for (const PartPrice &p : library.prices) {
        if (p.kind == PriceKind::Part ? listed.contains(p.key) : lengths.contains(p.key))
            continue;
        const QString kind = p.kind == PriceKind::Part       ? tr("Other part")
                             : p.kind == PriceKind::Item     ? tr("Other item")
                             : p.kind == PriceKind::Cable    ? tr("Cable")
                             : p.kind == PriceKind::Sleeving ? tr("Sleeving")
                                                             : tr("Wire");
        QString name = p.key;
        if (p.kind == PriceKind::Sleeving && name.startsWith(u"text:"))
            name.remove(0, 5);
        if (p.kind == PriceKind::Wire)
            name = name.section(u'|', -1) + u' ' + name.section(u'|', 0, -2);
        addRow(p.kind, p.key, kind, name.trimmed(), {});
    }
    m_filling = false;
    applyFilter();
    TableColumns::find(m_table)->fitColumns(Description);
}

void PricesPage::addRow(PriceKind kind, const QString &key, const QString &kindText, const QString &name, const QString &description)
{
    const int row = m_table->rowCount();
    m_table->insertRow(row);
    const QStringList texts{kindText, name, description, {}, perLength(kind) ? bom::priceLengthUnit(preferences::defaultUnits()) : tr("each"), {}, {}};
    for (int column = 0; column < ColumnCount; ++column) {
        auto *item = new QTableWidgetItem(texts[column]);
        const bool editable = column == Price || (column == MinQuantity && !perLength(kind));
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | (editable ? Qt::ItemIsEditable : Qt::NoItemFlags));
        if (column == Price || column == MinQuantity)
            item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        m_table->setItem(row, column, item);
    }
    m_table->item(row, Name)->setData(kKindRole, int(kind));
    m_table->item(row, Name)->setData(kKeyRole, key);
    showPrice(row);
}

void PricesPage::showPrice(int row)
{
    const QTableWidgetItem *name = m_table->item(row, Name);
    const auto kind = PriceKind(name->data(kKindRole).toInt());
    const PartPrice *price = m_library.price(kind, name->data(kKeyRole).toString());
    const bool was = m_filling;
    m_filling = true;
    m_table->item(row, Price)->setText(
        price ? bom::unitPriceText(perLength(kind) ? bom::pricePerShownLength(price->price, preferences::defaultUnits()) : price->price,
                                   QLocale())
              : QString());
    m_table->item(row, MinQuantity)->setText(price && price->minQuantity > 1 ? QLocale().toString(price->minQuantity) : QString());
    m_table->item(row, Date)->setText(price ? price->date : QString());
    m_filling = was;
}

void PricesPage::commit(int row, int column)
{
    const QTableWidgetItem *name = m_table->item(row, Name);
    const auto kind = PriceKind(name->data(kKindRole).toInt());
    const QString key = name->data(kKeyRole).toString();
    const PartPrice *had = m_library.price(kind, key);
    PartPrice price = had ? *had : PartPrice{kind, key, 0, 1, {}};
    if (column == Price) {
        std::optional<double> typed;
        if (readPrice(m_table->item(row, Price)->text(), &typed)) {
            if (typed) {
                price.price = perLength(kind) ? bom::pricePerMeter(*typed, preferences::defaultUnits()) : *typed;
                price.date = QDate::currentDate().toString(Qt::ISODate);
                m_library.setPrice(price);
            } else {
                m_library.clearPrice(kind, key);
            }
        }
    } else if (had) {
        const QString text = m_table->item(row, MinQuantity)->text().trimmed();
        bool ok = false;
        const int count = QLocale().toInt(text, &ok);
        if (text.isEmpty() || (ok && count >= 1)) {
            price.minQuantity = text.isEmpty() ? 1 : count;
            m_library.setPrice(price);
        }
    }
    showPrice(row); // as understood, or as it was
}

void PricesPage::applyFilter()
{
    const QStringList words = m_filter->text().split(u' ', Qt::SkipEmptyParts);
    for (int row = 0; row < m_table->rowCount(); ++row) {
        QString text;
        for (int column : {Kind, Name, Description})
            text += m_table->item(row, column)->text() + u' ';
        bool shown = !m_blankOnly->isChecked() || m_table->item(row, Price)->text().isEmpty();
        for (const QString &word : words)
            shown = shown && text.contains(word, Qt::CaseInsensitive);
        m_table->setRowHidden(row, !shown);
    }
}

} // namespace tbh::app
