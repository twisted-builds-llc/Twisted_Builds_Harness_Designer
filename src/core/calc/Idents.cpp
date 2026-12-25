// SPDX-License-Identifier: GPL-3.0-or-later
#include "calc/Idents.h"

#include "calc/Bundle.h"

#include <QCoreApplication>

namespace tbh::calc {

using namespace Qt::StringLiterals;

namespace {

class Tr
{
    Q_DECLARE_TR_FUNCTIONS(tbh::calc)
};

bool isDigit(QChar c)
{
    return c >= u'0' && c <= u'9'; // not QChar::isDigit(): that takes other scripts' digits
}

} // namespace

QString identDigits(const QString &circuitId)
{
    QString digits;
    for (const QChar c : circuitId)
        if (isDigit(c))
            digits += c;
    return digits;
}

QString defaultIdentColor(int digit)
{
    static const QString colors[] = {u"BLK"_s, u"BRN"_s, u"RED"_s, u"ORN"_s, u"YEL"_s,
                                     u"GRN"_s, u"BLU"_s, u"VIO"_s, u"GRY"_s, u"WHT"_s};
    return digit >= 0 && digit <= 9 ? colors[digit] : QString();
}

QString wireIdents(const Wire &wire, bool endB)
{
    return endB ? wire.identB.value_or(wire.identA) : wire.identA;
}

QString identText(const QString &digits)
{
    QStringList parts;
    for (const QChar c : digits)
        parts << QString(c);
    return parts.join(u'-');
}

QString identText(const QString &endA, const QString &endB)
{
    if (endA == endB)
        return identText(endA);
    auto side = [](const QString &digits) { return digits.isEmpty() ? Tr::tr("none") : identText(digits); };
    return Tr::tr("A %1; B %2").arg(side(endA), side(endB));
}

const IdentPart *identPartFor(const Library &library, int digit, double wireOdMm)
{
    for (const IdentPart &p : library.identParts)
        if (p.digit == digit && (!p.wireMinMm || wireOdMm >= *p.wireMinMm) && (!p.wireMaxMm || wireOdMm <= *p.wireMaxMm))
            return &p;
    return nullptr;
}

std::vector<IdentMarker> identMarkers(const Library &library, const Wire &wire, const QString &digits)
{
    std::vector<IdentMarker> markers;
    if (digits.isEmpty())
        return markers;
    const double od = wireOuterDiameter(library, wire).odMm;
    for (const QChar c : digits) {
        if (!isDigit(c))
            continue;
        IdentMarker marker;
        marker.digit = c.unicode() - u'0';
        marker.part = identPartFor(library, marker.digit, od);
        marker.color = marker.part && !marker.part->color.isEmpty() ? marker.part->color
                                                                    : defaultIdentColor(marker.digit);
        markers.push_back(marker);
    }
    return markers;
}

void changeCircuitId(Wire &wire, const QString &circuitId)
{
    const QString before = identDigits(wire.circuitId);
    const QString after = identDigits(circuitId);
    if (!before.isEmpty()) {
        if (wire.identA == before)
            wire.identA = after;
        if (wire.identB == before)
            wire.identB = after;
    }
    wire.circuitId = circuitId;
}

void fillIdents(Wire &wire)
{
    wire.identA = identDigits(wire.circuitId);
    wire.identB.reset();
}

} // namespace tbh::calc
