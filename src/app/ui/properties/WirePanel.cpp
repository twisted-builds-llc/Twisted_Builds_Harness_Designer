// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/properties/WirePanel.h"

#include "Document.h"
#include "commands/EditOps.h"
#include "commands/EntityCommands.h"
#include "commands/UndoBatch.h"
#include "calc/Bundle.h"
#include "calc/Idents.h"
#include "calc/PartFit.h"
#include "model/Queries.h"
#include "ui/Format.h"
#include "ui/IdentStrip.h"
#include "ui/LengthFeedback.h"
#include "ui/properties/ConnectionPointsBox.h"
#include "ui/properties/PanelWidgets.h"
#include "ui/properties/SpliceCoveringEditor.h"

#include <QCoreApplication>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QCompleter>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QToolButton>
#include <QVBoxLayout>

namespace tbh::app {

WirePanel::WirePanel(Document *document, QWidget *parent)
    : QWidget(parent)
    , m_document(document)
    , m_title(new QLabel(this))
    , m_name(new QLineEdit(this))
    , m_circuitId(new QLineEdit(this))
    , m_base(new WireColorCombo(false, this))
    , m_stripe(new WireColorCombo(true, this))
    , m_baseCustom(new QPushButton(tr("..."), this))
    , m_stripeCustom(new QPushButton(tr("..."), this))
    , m_gauge(new GaugeEditor(this))
    , m_wireType(new QComboBox(this))
    , m_outerDiameter(new QLabel(this))
    , m_length(new QLabel(this))
    , m_lengthDetail(new QLabel(this))
    , m_lengthOverride(new QLineEdit(this))
    , m_overrideUnits(new QLabel(this))
    , m_factory(new QCheckBox(tr("Factor&y wire (already there, not built)"), this))
{
    m_title->setWordWrap(true);
    QFont titleFont = m_title->font();
    titleFont.setBold(true);
    m_title->setFont(titleFont);
    for (QPushButton *button : {m_baseCustom, m_stripeCustom})
        button->setFixedWidth(32);
    m_baseCustom->setToolTip(tr("Pick a custom wire color"));
    m_baseCustom->setAccessibleName(tr("Pick a custom wire color"));
    m_stripeCustom->setToolTip(tr("Pick a custom stripe color"));
    m_stripeCustom->setAccessibleName(tr("Pick a custom stripe color"));
    m_base->setAccessibleName(tr("Wire color"));
    m_stripe->setAccessibleName(tr("Stripe color"));
    m_gauge->setAccessibleName(tr("Gauge"));
    m_wireType->setAccessibleName(tr("Wire type"));
    m_lengthOverride->setAccessibleName(tr("Length override"));
    m_length->setAccessibleName(tr("Cut length"));
    m_lengthDetail->setAccessibleName(tr("How the cut length was calculated"));
    m_wireType->setToolTip(tr("Wire types and their outer diameters come from the parts library "
                              "(Edit > Parts Library)."));
    m_outerDiameter->setWordWrap(true);
    QFont lengthFont = m_length->font();
    lengthFont.setBold(true);
    m_length->setFont(lengthFont);
    m_length->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_lengthDetail->setWordWrap(true);
    m_lengthDetail->setTextInteractionFlags(Qt::TextSelectableByMouse);
    QFont detailFont = m_lengthDetail->font();
    detailFont.setPointSizeF(detailFont.pointSizeF() * 0.9);
    m_lengthDetail->setFont(detailFont);
    m_lengthOverride->setPlaceholderText(tr("none"));

    auto row = [this](QWidget *a, QWidget *b) {
        auto *layout = new QHBoxLayout;
        layout->addWidget(a, 1);
        layout->addWidget(b);
        return layout;
    };
    auto *form = new QFormLayout;
    form->addRow(m_title);
    form->addRow(tr("Circuit &ID:"), m_circuitId);
    form->addRow(tr("&Name:"), m_name);
    // #29: ident markers, by the digits they stand for.
    m_identA = new QLineEdit(this);
    m_identA->setObjectName(QStringLiteral("identA"));
    m_identA->setAccessibleName(tr("Ident markers"));
    m_identA->setToolTip(tr("Ident markers: small colored heat shrink sleeves on the wire's ends, one for each digit "
                            "typed here. The first is the one nearest the connector. Empty: none. How many an "
                            "end may have is set in the harness's Properties (nothing selected)."));
    m_fillIdents = new QPushButton(tr("From circuit ID"), this);
    m_fillIdents->setObjectName(QStringLiteral("fillIdents"));
    m_fillIdents->setToolTip(tr("Put the markers that spell the circuit ID on both ends, e.g. C012: 0-1-2. With "
                                "several wires selected, each gets its own."));
    m_identsDiffer = new QCheckBox(tr("Different markers on end B"), this);
    m_identsDiffer->setObjectName(QStringLiteral("identsDiffer"));
    m_identB = new QLineEdit(this);
    m_identB->setObjectName(QStringLiteral("identB"));
    m_identB->setAccessibleName(tr("Ident markers on end B"));
    for (QLineEdit *edit : {m_identA, m_identB})
        edit->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("[0-9]*")), edit));
    m_identStrip = new IdentStrip(this);
    auto *identLabel = new QLabel(tr("Ident &markers:"), this);
    identLabel->setBuddy(m_identA);
    form->addRow(identLabel, row(m_identA, m_fillIdents));
    form->addRow(m_identsDiffer);
    form->addRow(tr("End B:"), m_identB);
    form->addRow(m_identStrip);
    form->addRow(tr("Color:"), row(m_base, m_baseCustom));
    form->addRow(tr("Stripe:"), row(m_stripe, m_stripeCustom));
    form->addRow(tr("Gauge:"), m_gauge);
    form->addRow(tr("Wire &type:"), m_wireType);
    form->addRow(tr("Outer diameter:"), m_outerDiameter);
    form->addRow(tr("Cut length:"), m_length);
    form->addRow(m_lengthDetail);
    form->addRow(tr("Length override:"), row(m_lengthOverride, m_overrideUnits));
    m_trimTo = new QLineEdit(this);
    m_trimTo->setAccessibleName(tr("Trim to"));
    m_trimTo->setToolTip(tr("The length to trim this supplied lead to, e.g. to stagger splices or cut down a long "
                            "lead. Empty: the length its route needs."));
    m_trimUnits = new QLabel(this);
    m_trimRow = new QWidget(this);
    {
        auto *trimLayout = row(m_trimTo, m_trimUnits);
        trimLayout->setContentsMargins(0, 0, 0, 0);
        m_trimRow->setLayout(trimLayout);
    }
    auto *trimLabel = new QLabel(tr("T&rim to:"), this);
    trimLabel->setBuddy(m_trimTo);
    form->addRow(trimLabel, m_trimRow);
    m_form = form;
    // #16 D12-3: a lead of a placed pre-made part: which, and Detach.
    m_suppliedRow = new QWidget(this);
    {
        auto *suppliedLayout = new QHBoxLayout(m_suppliedRow);
        suppliedLayout->setContentsMargins(0, 0, 0, 0);
        m_suppliedBy = new QLabel(m_suppliedRow);
        m_suppliedBy->setWordWrap(true);
        m_detach = new QPushButton(tr("&Detach from pre-made part"), m_suppliedRow);
        m_detach->setToolTip(tr("Make the whole copy (its housing, contacts and leads) ordinary parts again, to "
                                "change them; the bill of materials then counts them one by one"));
        suppliedLayout->addWidget(m_suppliedBy, 1);
        suppliedLayout->addWidget(m_detach);
    }
    form->addRow(m_suppliedRow);
    connect(m_detach, &QPushButton::clicked, this, [this] {
        std::vector<PremadeTag> tags;
        for (const Wire &w : selectedWires())
            if (w.premade.isSet() && std::find(tags.begin(), tags.end(), w.premade) == tags.end())
                tags.push_back(w.premade);
        UndoBatch batch(m_document->undoStack(), tr("Detach from pre-made part"));
        for (const PremadeTag &tag : tags)
            batch.push(detachPremadeCopy(m_document->model(), tag));
    });
    m_factory->setToolTip(tr("Part of the existing (factory) harness: drawn dashed, and left out of "
                             "the BOM, cut list and pinouts. Right-click a wire to cut it for an add-on."));
    form->addRow(m_factory);

    m_endA = makeEndEditor(tr("End A"));
    m_endB = makeEndEditor(tr("End B"));

    auto *layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(m_endA.box);
    layout->addWidget(m_endB.box);
    layout->addStretch();

    m_circuitId->setToolTip(tr("Unique circuit number for build prints. New wires are numbered "
                               "automatically; the Problems panel flags an ID used twice."));
    connect(m_circuitId, &QLineEdit::editingFinished, this, [this] {
        const QString id = m_circuitId->text().trimmed();
        apply([&](Wire &w) { calc::changeCircuitId(w, id); }, tr("Change circuit ID"));
    });
    connect(m_identA, &QLineEdit::editingFinished, this, [this] { commitIdents(m_identA, false); });
    connect(m_identB, &QLineEdit::editingFinished, this, [this] { commitIdents(m_identB, true); });
    connect(m_fillIdents, &QPushButton::clicked, this, [this] {
        apply([](Wire &w) { calc::fillIdents(w); }, tr("Ident markers from circuit ID"));
    });
    connect(m_identsDiffer, &QCheckBox::clicked, this, [this](bool on) {
        apply([on](Wire &w) {
            if (on)
                w.identB = calc::wireIdents(w, true);
            else
                w.identB.reset();
        }, on ? tr("Different ident markers on end B") : tr("Same ident markers on both ends"));
        if (on)
            m_identB->setFocus();
    });
    connect(m_name, &QLineEdit::editingFinished, this, [this] {
        const QString name = m_name->text();
        apply([&](Wire &w) { w.name = name; }, tr("Rename wire"));
    });
    auto commitColor = [this](WireColorCombo *combo, bool stripe) {
        const auto value = combo->value();
        if (!value) {
            refresh(); // invalid or "(multiple)" left empty: restore
            return;
        }
        apply([&](Wire &w) { (stripe ? w.stripeColor : w.baseColor) = *value; },
              stripe ? tr("Set stripe color") : tr("Set wire color"));
        rememberStyle();
    };
    for (auto [combo, stripe] : {std::pair{m_base, false}, std::pair{m_stripe, true}}) {
        connect(combo, &QComboBox::activated, this, [=] { commitColor(combo, stripe); });
        connect(combo->lineEdit(), &QLineEdit::editingFinished, this, [=] { commitColor(combo, stripe); });
    }
    for (auto [button, combo, stripe] :
         {std::tuple{m_baseCustom, m_base, false}, std::tuple{m_stripeCustom, m_stripe, true}}) {
        connect(button, &QPushButton::clicked, this, [=, this] {
            const QColor color = QColorDialog::getColor(Qt::white, this, tr("Wire Color"));
            if (!color.isValid())
                return;
            combo->setValue(color.name());
            commitColor(combo, stripe);
        });
    }
    m_gauge->onCommit = [this] {
        const auto gauge = m_gauge->value();
        if (!gauge) {
            refresh();
            return;
        }
        apply([&](Wire &w) { w.gauge = *gauge; }, tr("Set gauge"));
        rememberStyle();
    };
    connect(m_wireType, &QComboBox::activated, this, [this] {
        const QVariant data = m_wireType->currentData();
        if (!data.isValid())
            return; // "(multiple)" placeholder
        const QString type = data.toString();
        apply([&](Wire &w) { w.wireTypeId = type; }, tr("Set wire type"));
        rememberStyle();
    });
    connect(m_lengthOverride, &QLineEdit::editingFinished, this, [this] {
        if (!m_lengthOverride->isModified())
            return; // not typed in: the shown text is rounded, or empty for "(multiple)"
        std::optional<double> mm;
        if (!m_lengthOverride->text().trimmed().isEmpty()) {
            mm = readTypedLength(m_lengthOverride, m_document->model()->harness().info.units);
            if (!mm) {
                refresh();
                return;
            }
        }
        auto command = setLengthOverride(m_document->model(), m_ids, mm);
        if (command->childCount() > 0)
            m_document->undoStack()->push(command.release());
        else
            refresh(); // e.g. a pre-made lead always has a length: shown again
    });
    connect(m_trimTo, &QLineEdit::editingFinished, this, [this] {
        if (!m_trimTo->isModified())
            return; // not typed in: the shown text is rounded, or empty for "(multiple)"
        std::optional<double> mm;
        if (!m_trimTo->text().trimmed().isEmpty()) {
            mm = readTypedLength(m_trimTo, m_document->model()->harness().info.units);
            if (!mm) {
                refresh();
                return;
            }
        }
        apply([&](Wire &w) { w.trimToMm = mm; }, tr("Set trim to"));
    });

    connect(m_factory, &QCheckBox::clicked, this, [this](bool on) {
        apply([&](Wire &w) { w.factory = on; }, on ? tr("Mark as factory wire") : tr("Mark as add-on wire"));
    });

    HarnessModel *model = document->model();
    connect(model, &HarnessModel::entityChanged, this, [this](EntityKind kind, const QString &id) {
        if ((kind == EntityKind::Wire && m_ids.contains(id)) || kind == EntityKind::FreeEnd)
            refresh();
    });
    connect(model, &HarnessModel::infoChanged, this, &WirePanel::refresh);
    // Lengths depend on the layout and settings.
    connect(model, &HarnessModel::settingsChanged, this, &WirePanel::refresh);
    connect(model, &HarnessModel::libraryChanged, this, &WirePanel::refresh);
    for (auto signal : {&HarnessModel::entityAdded, &HarnessModel::entityChanged, &HarnessModel::entityRemoved})
        connect(model, signal, this, [this](EntityKind kind) {
            if (isVisible() && (kind == EntityKind::LayoutNode || kind == EntityKind::LayoutSegment))
                refresh();
        });
}

void WirePanel::commitIdents(QLineEdit *edit, bool endB)
{
    if (!edit->isModified())
        return; // not typed in: empty for "(multiple)"
    const QString digits = calc::identDigits(edit->text());
    apply([&](Wire &w) {
        if (endB)
            w.identB = digits;
        else
            w.identA = digits;
    }, endB ? tr("Set ident markers on end B") : tr("Set ident markers"));
    edit->setModified(false);
}

void WirePanel::refreshIdents(const std::vector<Wire> &wires)
{
    const Wire &first = wires.front();
    const int most = m_document->model()->harness().settings.maxIdents;
    auto same = [&](auto getter) {
        return std::all_of(wires.begin(), wires.end(), [&](const Wire &w) { return getter(w) == getter(first); });
    };
    // Typing stops at the harness's limit; markers already over it (from a long circuit ID,
    // or a limit lowered since) show in full.
    auto show = [&](QLineEdit *edit, bool endB) {
        const QSignalBlocker block(edit);
        const bool equal = same([endB](const Wire &w) { return calc::wireIdents(w, endB); });
        const QString digits = equal ? calc::wireIdents(first, endB) : QString();
        edit->setMaxLength(std::max(most, int(digits.size())));
        edit->setText(digits);
        edit->setPlaceholderText(equal ? tr("none") : tr("(multiple)"));
    };
    show(m_identA, false);
    show(m_identB, true);
    {
        const QSignalBlocker block(m_identsDiffer);
        if (same([](const Wire &w) { return w.identB.has_value(); })) {
            m_identsDiffer->setTristate(false);
            m_identsDiffer->setChecked(first.identB.has_value());
        } else {
            m_identsDiffer->setCheckState(Qt::PartiallyChecked);
        }
    }
    m_form->setRowVisible(m_identB, m_identsDiffer->checkState() == Qt::Checked);
    m_fillIdents->setEnabled(std::any_of(wires.begin(), wires.end(), [](const Wire &w) {
        return !calc::identDigits(w.circuitId).isEmpty();
    }));
    IdentEnds ends;
    if (wires.size() == 1)
        ends = identEnds(m_document->model()->library(), first);
    m_identStrip->setEnds(ends);
    m_identStrip->setToolTip(calc::identText(ends.digitsA, ends.digitsB));
    m_form->setRowVisible(m_identStrip, !ends.isEmpty());
}

void WirePanel::refreshLength(const std::vector<Wire> &wires)
{
    const Harness &h = m_document->model()->harness();
    const calc::LayoutGraph graph(h);
    if (wires.size() == 1) {
        const WireLengthText text = describeWireLength(h, wires.front(), calc::wireLength(h, graph, wires.front()));
        m_length->setText(text.headline);
        m_lengthDetail->setText(text.detail);
        m_length->setToolTip(text.calculated);
        m_lengthDetail->setToolTip(text.calculated);
        return;
    }
    m_length->setToolTip({});
    m_lengthDetail->setToolTip({});
    double total = 0;
    int unknown = 0;
    for (const Wire &w : wires) {
        const calc::WireLength l = calc::wireLength(h, graph, w);
        if (l.isKnown())
            total += l.cutMm;
        else
            ++unknown;
    }
    m_length->setText(tr("%1 total").arg(formatLength(total, h.info.units)));
    m_lengthDetail->setText(unknown ? tr("%n selected wire(s) without a length and not counted.", nullptr, unknown)
                                    : QString());
}

WirePanel::EndEditor WirePanel::makeEndEditor(const QString &title)
{
    EndEditor e;
    e.box = new QGroupBox(title, this);
    e.description = new QLabel(e.box);
    e.description->setWordWrap(true);
    e.freeEnd = new FreeEndEditor(m_document, e.box);
    auto *layout = new QVBoxLayout(e.box);
    layout->addWidget(e.description);
    layout->addWidget(e.freeEnd);
    return e;
}

std::vector<Wire> WirePanel::selectedWires() const
{
    std::vector<Wire> wires;
    for (const Wire &w : m_document->model()->harness().wires) {
        if (m_ids.contains(w.id))
            wires.push_back(w);
    }
    return wires;
}

void WirePanel::setWires(const QSet<QString> &ids)
{
    m_ids = ids;
    refresh();
}

void WirePanel::refresh()
{
    const std::vector<Wire> wires = selectedWires();
    if (wires.empty())
        return;
    const Harness &h = m_document->model()->harness();
    const Wire &first = wires.front();
    const bool single = wires.size() == 1;
    auto same = [&](auto getter) {
        return std::all_of(wires.begin(), wires.end(), [&](const Wire &w) { return getter(w) == getter(first); });
    };

    const QSignalBlocker b0(m_circuitId);
    m_circuitId->setEnabled(single);
    m_circuitId->setText(single ? first.circuitId : QString());
    refreshIdents(wires);
    const QSignalBlocker b1(m_name), b2(m_base), b3(m_stripe), b4(m_wireType), b5(m_lengthOverride), b6(m_trimTo);
    m_title->setText(single ? describeWire(h, first) : tr("%n wires selected", nullptr, int(wires.size())));
    m_name->setEnabled(single);
    m_name->setText(single ? first.name : QString());

    if (same([](const Wire &w) { return w.baseColor; }))
        m_base->setValue(first.baseColor);
    else
        m_base->setMixed();
    if (same([](const Wire &w) { return w.stripeColor; }))
        m_stripe->setValue(first.stripeColor);
    else
        m_stripe->setMixed();
    if (same([](const Wire &w) { return w.gauge; }))
        m_gauge->setValue(first.gauge);
    else
        m_gauge->setMixed();
    const Library &library = m_document->model()->library();
    const bool mixedType = !same([](const Wire &w) { return w.wireTypeId; });
    m_wireType->clear();
    if (mixedType)
        m_wireType->addItem(tr("(multiple)")); // no data: not applicable
    m_wireType->addItem(tr("None"), QString());
    for (const WireType &t : library.wireTypes)
        m_wireType->addItem(t.approximate ? tr("%1 (approx.)").arg(t.name) : t.name, t.id);
    if (!mixedType && !first.wireTypeId.isEmpty() && !library.wireType(first.wireTypeId))
        m_wireType->addItem(tr("%1 (not in library)").arg(first.wireTypeId), first.wireTypeId);
    m_wireType->setCurrentIndex(mixedType ? 0 : std::max(0, m_wireType->findData(first.wireTypeId)));

    if (single) {
        const calc::WireDiameter od = calc::wireOuterDiameter(library, first);
        const WireType *type = library.wireType(first.wireTypeId);
        QString text = formatLength(od.odMm, h.info.units);
        if (od.estimated)
            text += QLatin1Char(' ') + tr("(estimated from the gauge; add this type and gauge to the parts library)");
        else if (type && type->approximate)
            text += QLatin1Char(' ') + tr("(approximate library value)");
        m_outerDiameter->setText(text);
    } else {
        m_outerDiameter->setText(tr("(several wires)"));
    }

    const Units units = h.info.units;
    m_overrideUnits->setText(unitsSymbol(units));
    // #16 D12-3: a lead of a pre-made part: its wire is read-only. Its length is not (Dale,
    // 2026-12-27): parts come out longer or shorter than listed.
    QStringList suppliers;
    for (const Wire &w : wires)
        if (w.premade.isSet() && !suppliers.contains(w.premade.partNumber))
            suppliers << w.premade.partNumber;
    const bool supplied = !suppliers.isEmpty();
    m_form->setRowVisible(m_suppliedRow, supplied);
    m_suppliedBy->setText(tr("Supplied by %1").arg(suppliers.join(tr(", "))));
    for (QWidget *w : std::initializer_list<QWidget *>{m_base, m_stripe, m_baseCustom, m_stripeCustom, m_gauge, m_wireType})
        w->setEnabled(!supplied);
    m_lengthOverride->setToolTip(supplied ? tr("The length this lead came with. Type another for this lead alone, e.g. "
                                               "one ordered or measured longer; other copies of the part keep theirs.")
                                          : tr("The length to cut, in place of the calculated one. For this wire only."));
    // Trim to: only supplied wires with a bare end are trimmed.
    const bool trimmable = std::all_of(wires.begin(), wires.end(), [](const Wire &w) {
        return w.premade.isSet() && (!w.crimpA || !w.crimpB);
    });
    m_form->setRowVisible(m_trimRow, trimmable);
    m_trimUnits->setText(unitsSymbol(units));
    if (trimmable) {
        QString needed = tr("as its route needs");
        if (wires.size() == 1) {
            Wire asCut = first;
            asCut.lengthOverrideMm.reset();
            if (const calc::WireLength length = calc::wireLength(h, calc::LayoutGraph(h), asCut); length.isKnown())
                needed = tr("%1, as its route needs").arg(formatLength(length.cutMm, units));
        }
        if (same([](const Wire &w) { return w.trimToMm; })) {
            m_trimTo->setText(first.trimToMm ? QLocale().toString(mmToUnits(*first.trimToMm, units), 'f', 2) : QString());
            m_trimTo->setPlaceholderText(needed);
        } else {
            m_trimTo->setText(QString()); // not clear(): that counts as typing
            m_trimTo->setPlaceholderText(tr("(multiple)"));
        }
    }
    if (same([](const Wire &w) { return w.lengthOverrideMm; })) {
        m_lengthOverride->setText(first.lengthOverrideMm
                                      ? QLocale().toString(mmToUnits(*first.lengthOverrideMm, units), 'f', 2)
                                      : QString());
        m_lengthOverride->setPlaceholderText(tr("none"));
    } else {
        m_lengthOverride->setText(QString()); // not clear(): that counts as typing
        m_lengthOverride->setPlaceholderText(tr("(multiple)"));
    }

    {
        const QSignalBlocker block(m_factory);
        if (same([](const Wire &w) { return w.factory; })) {
            m_factory->setTristate(false);
            m_factory->setChecked(first.factory);
        } else {
            m_factory->setCheckState(Qt::PartiallyChecked);
        }
    }

    refreshLength(wires);

    m_endA.box->setVisible(single);
    m_endB.box->setVisible(single);
    if (single) {
        refreshEnd(m_endA, first, false);
        refreshEnd(m_endB, first, true);
    }
}

void WirePanel::refreshEnd(EndEditor &e, const Wire &wire, bool endB)
{
    const WireEnd &end = endB ? wire.endB : wire.endA;
    const auto *free = std::get_if<FreeEndRef>(&end);
    e.description->setText(describeWireEnd(m_document->model()->harness(), end));
    e.freeEnd->setVisible(free != nullptr);
    if (free)
        e.freeEnd->setFreeEnd(free->freeEndId);
}

void WirePanel::apply(const std::function<void(Wire &)> &change, const QString &undoText)
{
    std::vector<Wire> wires = selectedWires();
    for (Wire &w : wires)
        change(w);
    auto command = updateWires(m_document->model(), wires, undoText);
    if (command->childCount() > 0)
        m_document->undoStack()->push(command.release());
}

void WirePanel::rememberStyle()
{
    const std::vector<Wire> wires = selectedWires();
    if (wires.empty())
        return;
    const Wire &w = wires.front();
    m_document->setWireStyle({w.baseColor, w.stripeColor, w.gauge, w.wireTypeId});
}

// ---- FreeEndEditor -----------------------------------------------------------------

namespace {

class SymbolTr
{
    Q_DECLARE_TR_FUNCTIONS(SchematicSymbol)
};

// The schematic symbol choices of a splice or free end.
QComboBox *symbolCombo(QWidget *parent)
{
    auto *combo = new QComboBox(parent);
    combo->addItem(SymbolTr::tr("None"), int(SchematicSymbol::None));
    combo->addItem(SymbolTr::tr("Ground"), int(SchematicSymbol::Ground));
    combo->addItem(SymbolTr::tr("Chassis ground"), int(SchematicSymbol::ChassisGround));
    combo->addItem(SymbolTr::tr("Power (label names the supply)"), int(SchematicSymbol::Power));
    combo->setToolTip(SymbolTr::tr("Drawn on the schematic so a ground or supply point stands out. "
                                   "The part itself does not change."));
    return combo;
}

} // namespace

FreeEndEditor::FreeEndEditor(Document *document, QWidget *parent)
    : QWidget(parent)
    , m_document(document)
    , m_kind(new QComboBox(this))
    , m_terminal(new QLineEdit(this))
    , m_label(new QLineEdit(this))
    , m_symbol(symbolCombo(this))
{
    m_kind->addItem(tr("Flying lead"), int(FreeEndKind::FlyingLead));
    m_kind->addItem(tr("Eyelet"), int(FreeEndKind::Eyelet));
    m_kind->addItem(tr("Ring terminal"), int(FreeEndKind::RingTerminal));
    m_kind->addItem(tr("Bare end"), int(FreeEndKind::Bare));
    m_kind->addItem(tr("Cut (wire cut here)"), int(FreeEndKind::Cut));
    auto *form = new QFormLayout(this);
    form->setContentsMargins(0, 0, 0, 0);
    form->addRow(tr("End type:"), m_kind);
    form->addRow(tr("Terminal P/N:"), m_terminal);
    form->addRow(tr("Label:"), m_label);
    form->addRow(tr("Symbol:"), m_symbol);
    connect(m_kind, &QComboBox::activated, this, &FreeEndEditor::commit);
    connect(m_symbol, &QComboBox::activated, this, &FreeEndEditor::commit);
    connect(m_terminal, &QLineEdit::editingFinished, this, &FreeEndEditor::commit);
    connect(m_label, &QLineEdit::editingFinished, this, &FreeEndEditor::commit);
    connect(document->model(), &HarnessModel::entityChanged, this, [this](EntityKind kind, const QString &id) {
        if (kind == EntityKind::FreeEnd && id == m_id)
            refresh();
    });
}

void FreeEndEditor::setFreeEnd(const QString &id)
{
    m_id = id;
    refresh();
}

void FreeEndEditor::refresh()
{
    const FreeEnd *f = m_document->model()->find<FreeEnd>(m_id);
    if (!f)
        return;
    const QSignalBlocker b1(m_kind), b2(m_terminal), b3(m_label), b4(m_symbol);
    m_kind->setCurrentIndex(m_kind->findData(int(f->kind)));
    m_terminal->setText(f->terminalPartNumber);
    m_label->setText(f->label);
    m_symbol->setCurrentIndex(m_symbol->findData(int(f->symbol)));
}

void FreeEndEditor::commit()
{
    const FreeEnd *current = m_document->model()->find<FreeEnd>(m_id);
    if (!current)
        return;
    FreeEnd updated = *current;
    updated.kind = FreeEndKind(m_kind->currentData().toInt());
    updated.terminalPartNumber = m_terminal->text();
    updated.label = m_label->text();
    updated.symbol = SchematicSymbol(m_symbol->currentData().toInt());
    if (auto command = updateFreeEnd(m_document->model(), updated, tr("Edit free end")))
        m_document->undoStack()->push(command.release());
}

// ---- SplicePanel -------------------------------------------------------------------

namespace {

QString coveringFitText(const calc::SpliceCoveringPick &pick, const calc::SpliceBody &splice, Units units)
{
    using Tr = SplicePanel;
    // What it has to go over: the wires, or the splice itself where that is thicker.
    const bool body = splice.diameterMm.value_or(0.0) > pick.bundleMm;
    if (!body && pick.wireCount == 0)
        return Tr::tr("Wire the splice, or enter its diameter, to see which heat shrink fits.");
    const QString over =
        body ? Tr::tr("the splice (%1)").arg(formatLength(*splice.diameterMm, units))
             : Tr::tr("the wires (%1)").arg(formatLength(pick.bundleMm, units));
    if (pick.sleeving) {
        const QString name = (pick.sleeving->family + u' ' + pick.sleeving->sizeLabel).trimmed();
        switch (pick.fit) {
        case calc::SleevingFit::Fits:
            return pick.automatic ? Tr::tr("Auto: %1 fits %2.").arg(name, over) : Tr::tr("%1 fits %2.").arg(name, over);
        case calc::SleevingFit::TooSmall:
            return Tr::tr("%1 is too small to go over %2.").arg(name, over);
        case calc::SleevingFit::ShrinkTooLoose:
            return Tr::tr("%1 is too loose when shrunk on %2.").arg(name, over);
        }
    }
    if (!pick.automatic)
        return Tr::tr("The chosen heat shrink is not in the parts library.");
    return pick.fit == calc::SleevingFit::ShrinkTooLoose
               ? Tr::tr("Auto: every heat shrink in the library is too loose when shrunk on %1.").arg(over)
               : Tr::tr("Auto: no heat shrink in the library goes over %1.").arg(over);
}

// The line under a splice's covering: what Auto picked, or how a chosen heat shrink fits,
// and whether it is long enough for the splice.
QString coveringText(const Harness &harness, const Library &library, const Splice &splice)
{
    if (splice.covering.kind != SpliceCoveringKind::HeatShrink)
        return {};
    const calc::SpliceCoveringPick pick = calc::spliceCoveringPart(harness, library, splice);
    const calc::SpliceBody body = calc::spliceBody(library, splice);
    QString text = coveringFitText(pick, body, harness.info.units);
    if (pick.tooShort)
        text += u' ' + QCoreApplication::translate("tbh::app::SplicePanel", "It is shorter than the splice (%1).")
                           .arg(formatLength(*body.lengthMm, harness.info.units));
    return text;
}

} // namespace

SplicePanel::SplicePanel(Document *document, QWidget *parent)
    : QWidget(parent)
    , m_document(document)
    , m_label(new QLineEdit(this))
    , m_partNumber(new QLineEdit(this))
    , m_parts(partCompleter(new QStandardItemModel(this), m_partNumber))
    , m_partFit(new QLabel(this))
    , m_buildUp(new QCheckBox(tr("&Built up with spare wire"), this))
    , m_symbol(symbolCombo(this))
    , m_connections(new ConnectionPointsBox(document, this))
{
    auto *form = new QFormLayout(this);
    form->addRow(tr("&Label:"), m_label);
    m_partNumber->setCompleter(m_parts);
    m_partNumber->setToolTip(tr("The splice you buy. Pick one from the parts library's Splices tab to check that its wires "
                                "fit, or leave it empty for a splice soldered or welded without a part."));
    auto *browse = new QToolButton(this);
    browse->setArrowType(Qt::DownArrow);
    browse->setToolTip(tr("Show the splices in the parts library"));
    browse->setAccessibleName(tr("Show library splices"));
    auto *partRow = new QHBoxLayout;
    partRow->addWidget(m_partNumber, 1);
    partRow->addWidget(browse);
    auto *partLabel = new QLabel(tr("Part nu&mber:"), this);
    partLabel->setBuddy(m_partNumber);
    form->addRow(partLabel, partRow);
    connect(browse, &QToolButton::clicked, this, [this] {
        m_partNumber->setFocus();
        showCompletions(m_parts, QString());
    });
    connect(m_parts, qOverload<const QString &>(&QCompleter::activated), this, &SplicePanel::commit, Qt::QueuedConnection);
    m_partFit->setObjectName(QStringLiteral("splicePartFit"));
    m_partFit->setWordWrap(true);
    form->addRow(QString(), m_partFit);
    m_buildUp->setToolTip(tr("Extra strands are crimped in with wires too small for the splice (CMA build-up): they are not "
                             "reported as too small."));
    form->addRow(QString(), m_buildUp);
    connect(m_buildUp, &QCheckBox::clicked, this, &SplicePanel::commit);
    form->addRow(tr("S&ymbol:"), m_symbol);
    // The splice's own size: optional, only for checking the heat shrink over it.
    auto sizeRow = [&](const QString &label, const QString &name, const QString &toolTip, QLabel *&units) {
        auto *field = new QLineEdit(this);
        field->setAccessibleName(name);
        field->setToolTip(toolTip);
        field->setPlaceholderText(tr("not set"));
        units = new QLabel(this);
        auto *layout = new QHBoxLayout;
        layout->addWidget(field, 1);
        layout->addWidget(units);
        auto *title = new QLabel(label, this);
        title->setBuddy(field);
        form->addRow(title, layout);
        return field;
    };
    m_bodyDiameter = sizeRow(tr("Splice &diameter:"), tr("Splice diameter"),
                             tr("The outside diameter of the splice itself, e.g. a butt splice (optional). Heat "
                                "shrink over it must be at least this large."),
                             m_bodyDiameterUnits);
    m_bodyLength = sizeRow(tr("Splice le&ngth:"), tr("Splice length"),
                           tr("The length of the splice itself (optional). Heat shrink over it must be at least "
                              "this long."),
                           m_bodyLengthUnits);
    for (auto [field, member, what] :
         {std::tuple{m_bodyDiameter, &Splice::bodyDiameterMm, tr("Set splice diameter")},
          std::tuple{m_bodyLength, &Splice::bodyLengthMm, tr("Set splice length")}}) {
        connect(field, &QLineEdit::editingFinished, this, [this, field, member, what] {
            const Splice *current = m_document->model()->find<Splice>(m_id);
            if (!current || !field->isModified())
                return; // not typed in: the shown text is rounded
            Splice updated = *current;
            if (field->text().trimmed().isEmpty()) {
                updated.*member = std::nullopt;
            } else if (const auto mm = readTypedLength(field, m_document->model()->harness().info.units, 1e-6)) {
                updated.*member = mm;
            } else {
                refresh();
                return;
            }
            if (updated != *current)
                m_document->undoStack()->push(new UpdateEntityCommand<Splice>(m_document->model(), updated, what));
        });
    }
    m_covering = new SpliceCoveringEditor(QString(), this, form); // rows line up with the ones above
    form->addRow(m_connections);
    connect(m_covering, &SpliceCoveringEditor::edited, this, [this](const QString &what) {
        const Splice *current = m_document->model()->find<Splice>(m_id);
        if (!current)
            return;
        Splice updated = *current;
        updated.covering = m_covering->covering();
        if (updated != *current)
            m_document->undoStack()->push(new UpdateEntityCommand<Splice>(m_document->model(), updated, what));
    });
    // How the covering fits follows the wires at the splice and the library.
    for (auto signal : {&HarnessModel::entityAdded, &HarnessModel::entityChanged, &HarnessModel::entityRemoved})
        connect(document->model(), signal, this, [this](EntityKind kind, const QString &) {
            if (kind == EntityKind::Wire)
                refresh();
        });
    connect(document->model(), &HarnessModel::libraryChanged, this, &SplicePanel::refresh);
    connect(document->model(), &HarnessModel::settingsChanged, this, &SplicePanel::refresh);
    connect(document->model(), &HarnessModel::infoChanged, this, &SplicePanel::refresh); // units
    connect(m_symbol, &QComboBox::activated, this, &SplicePanel::commit);
    connect(m_label, &QLineEdit::editingFinished, this, &SplicePanel::commit);
    connect(m_partNumber, &QLineEdit::editingFinished, this, &SplicePanel::commit);
    connect(document->model(), &HarnessModel::entityChanged, this, [this](EntityKind kind, const QString &id) {
        if (kind == EntityKind::Splice && id == m_id)
            refresh();
    });
}

void SplicePanel::setSplice(const QString &id)
{
    m_id = id;
    m_connections->setItem(SpliceRef{id});
    refresh();
}

// ---- FreeEndPanel ------------------------------------------------------------------

FreeEndPanel::FreeEndPanel(Document *document, QWidget *parent)
    : QWidget(parent)
    , m_editor(new FreeEndEditor(document, this))
    , m_connections(new ConnectionPointsBox(document, this))
{
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_editor);
    layout->addWidget(m_connections, 1);
}

void FreeEndPanel::setFreeEnd(const QString &id)
{
    m_editor->setFreeEnd(id);
    m_connections->setItem(FreeEndRef{id});
}

void SplicePanel::refresh()
{
    const Splice *s = m_document->model()->find<Splice>(m_id);
    if (!s)
        return;
    const QSignalBlocker b1(m_label), b2(m_partNumber), b3(m_symbol);
    m_label->setText(s->label);
    m_partNumber->setText(s->partNumber);
    m_symbol->setCurrentIndex(m_symbol->findData(int(s->symbol)));
    const Harness &h = m_document->model()->harness();
    const Library &library = m_document->model()->library();
    const Units units = h.info.units;
    for (auto [field, unitsLabel, value] : {std::tuple{m_bodyDiameter, m_bodyDiameterUnits, s->bodyDiameterMm},
                                            std::tuple{m_bodyLength, m_bodyLengthUnits, s->bodyLengthMm}}) {
        // 3 decimals in inches: 0.187 in and 0.19 in are different heat shrink sizes.
        field->setText(value ? QLocale().toString(mmToUnits(*value, units), 'f', units == Units::Inches ? 3 : 1)
                             : QString());
        unitsLabel->setText(unitsSymbol(units));
    }
    const calc::SpliceBody body = calc::spliceBody(library, *s); // the part's size, where none is typed
    for (auto [field, value] : {std::pair{m_bodyDiameter, body.diameterMm}, std::pair{m_bodyLength, body.lengthMm}})
        field->setPlaceholderText(value ? tr("%1, from the library").arg(formatLength(*value, units)) : tr("not set"));
    refreshPart(*s);
    m_covering->setUnits(units);
    m_covering->setLibrary(&library);
    m_covering->setCovering(s->covering);
    m_covering->setFitText(coveringText(h, library, *s));
}

void SplicePanel::refreshPart(const Splice &splice)
{
    const Library &library = m_document->model()->library();
    auto *items = static_cast<QStandardItemModel *>(m_parts->model());
    items->clear();
    for (const SplicePart &p : library.spliceParts) {
        QStringList details{p.style == SpliceStyle::Butt ? tr("butt") : tr("parallel")};
        for (const QString &detail : {calc::spliceRangeText(p), p.description})
            if (!detail.isEmpty())
                details << detail;
        const QString text = p.partNumber + QStringLiteral(" \u2014 ") + details.join(QStringLiteral(", "));
        auto *item = new QStandardItem(p.approximate ? tr("%1 (approx.)").arg(text) : text);
        item->setData(p.partNumber, Qt::UserRole);
        items->appendRow(item);
    }

    const SplicePart *part = library.splicePart(splice.partNumber);
    const QString range = part ? calc::spliceRangeText(*part) : QString();
    const QStringList problems = calc::splicePartMessages(m_document->model()->harness(), library, splice);
    QString text;
    if (!problems.isEmpty())
        text = problems.join(u'\n');
    else if (!range.isEmpty())
        text = part->style == SpliceStyle::Butt ? tr("Butt splice: takes %1 in each end.").arg(range)
                                                : tr("Parallel splice: takes %1, all its wires together.").arg(range);
    else if (!splice.partNumber.trimmed().isEmpty())
        text = part ? tr("The parts library has no wire sizes for it: its wires are not checked.")
                    : tr("Not on the parts library's Splices tab: its wires are not checked.");
    m_partFit->setText(text);
    m_partFit->setVisible(!text.isEmpty());
    const QSignalBlocker blocker(m_buildUp);
    m_buildUp->setChecked(splice.buildUp);
    m_buildUp->setVisible(splice.buildUp || !range.isEmpty());
}

void SplicePanel::commit()
{
    const Splice *current = m_document->model()->find<Splice>(m_id);
    if (!current)
        return;
    Splice updated = *current;
    updated.label = m_label->text();
    updated.partNumber = m_partNumber->text();
    updated.symbol = SchematicSymbol(m_symbol->currentData().toInt());
    updated.buildUp = m_buildUp->isChecked();
    if (updated != *current)
        m_document->undoStack()->push(
            new UpdateEntityCommand<Splice>(m_document->model(), updated, tr("Edit splice")));
}

} // namespace tbh::app
