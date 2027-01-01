// SPDX-License-Identifier: GPL-3.0-or-later
#include "Preferences.h"

#include "model/Queries.h"

#include <QCoreApplication>
#include <QSet>
#include <QLocale>
#include <QSettings>

#include <algorithm>

namespace tbh::app::preferences {

namespace {
constexpr auto kDefaultUnitsKey = "preferences/defaultUnits";
constexpr auto kAutosaveKey = "preferences/autosaveMinutes";
constexpr auto kNewWireSpacingKey = "preferences/newWireSpacing";
constexpr auto kMaxIdentsKey = "preferences/maxIdents";
constexpr auto kCurrencyKey = "preferences/currency";
constexpr auto kSpliceCoveringKindKey = "preferences/newSplice/covering";
constexpr auto kSpliceCoveringPartKey = "preferences/newSplice/coveringPart";
constexpr auto kSpliceCoveringTextKey = "preferences/newSplice/coveringText";
constexpr auto kSpliceCoveringLengthKey = "preferences/newSplice/coveringLengthMm";
constexpr auto kSpliceCoveringPickKey = "preferences/newSplice/autoPick";
constexpr auto kPanInputKey = "preferences/panInput";
constexpr auto kWheelPansKey = "preferences/wheelPans";
constexpr auto kCircuitSuggestionsKey = "preferences/circuitSuggestions";
constexpr auto kCircuitSuggestionDefaultsKey = "preferences/circuitSuggestionDefaults";
constexpr auto kAlwaysShowPanelsKey = "preferences/alwaysShowPanels";
constexpr auto kCheckPartsKey = "preferences/checkParts";
constexpr auto kRememberColumnWidthsKey = "preferences/rememberColumnWidths";
constexpr auto kTitleBlockLogoKey = "preferences/titleBlockLogo";
constexpr auto kTitleBlockTextKey = "preferences/titleBlockText";
constexpr auto kCompanyNameKey = "preferences/companyName";
constexpr auto kWireColorDisplayKey = "preferences/wireColorDisplay";
constexpr auto kBomTextSizeKey = "preferences/bomTextSize";
constexpr auto kBomWindowTextSizeKey = "preferences/bomWindowTextSize";
constexpr auto kPinoutTextSizeKey = "preferences/pinoutTextSize";
constexpr auto kPinoutWindowTextSizeKey = "preferences/pinoutWindowTextSize";

int textSize(const char *key)
{
    bool ok = false;
    const int points = QSettings().value(key, 0).toInt(&ok);
    if (!ok || points <= 0)
        return 0;
    return std::clamp(points, kMinBomTextSize, kMaxBomTextSize);
}

void setTextSize(const char *key, int points)
{
    QSettings().setValue(key, points <= 0 ? 0 : std::clamp(points, kMinBomTextSize, kMaxBomTextSize));
}

class Tr
{
    Q_DECLARE_TR_FUNCTIONS(Preferences)
};
}

Units defaultUnits()
{
    const QString symbol = QSettings().value(kDefaultUnitsKey).toString();
    return unitsFromSymbol(symbol).value_or(Units::Inches);
}

void setDefaultUnits(Units units)
{
    QSettings().setValue(kDefaultUnitsKey, unitsSymbol(units));
}

int autosaveMinutes()
{
    bool ok = false;
    const int minutes = QSettings().value(kAutosaveKey, 2).toInt(&ok);
    return ok && minutes >= 0 && minutes <= 60 ? minutes : 2;
}

void setAutosaveMinutes(int minutes)
{
    QSettings().setValue(kAutosaveKey, minutes);
}

SpliceCovering newSpliceCovering()
{
    QSettings settings;
    SpliceCovering covering;
    const QString kind = settings.value(kSpliceCoveringKindKey, QStringLiteral("heatShrink")).toString();
    covering.kind = kind == u"none"   ? SpliceCoveringKind::None
                    : kind == u"tape"  ? SpliceCoveringKind::Tape
                    : kind == u"other" ? SpliceCoveringKind::Other
                                       : SpliceCoveringKind::HeatShrink;
    covering.sleevingId = settings.value(kSpliceCoveringPartKey).toString();
    covering.text = settings.value(kSpliceCoveringTextKey).toString();
    bool ok = false;
    const double length = settings.value(kSpliceCoveringLengthKey, 25.4).toDouble(&ok);
    covering.lengthMm = ok && length > 0 ? length : 25.4;
    const QString pick = settings.value(kSpliceCoveringPickKey).toString();
    covering.autoPick = pick == u"adhesiveLined" ? ShrinkPick::AdhesiveLined
                        : pick == u"standard"     ? ShrinkPick::Standard
                                                  : ShrinkPick::Either;
    return covering;
}

void setNewSpliceCovering(const SpliceCovering &covering)
{
    QSettings settings;
    static const char *const kinds[] = {"none", "heatShrink", "tape", "other"};
    static const char *const picks[] = {"either", "adhesiveLined", "standard"};
    settings.setValue(kSpliceCoveringKindKey, QString::fromLatin1(kinds[int(covering.kind)]));
    settings.setValue(kSpliceCoveringPartKey, covering.sleevingId);
    settings.setValue(kSpliceCoveringTextKey, covering.text);
    settings.setValue(kSpliceCoveringLengthKey, covering.lengthMm);
    settings.setValue(kSpliceCoveringPickKey, QString::fromLatin1(picks[int(covering.autoPick)]));
}

bool slackWarning()
{
    return QSettings().value("preferences/slackWarning", true).toBool();
}

void setSlackWarning(bool on)
{
    QSettings().setValue("preferences/slackWarning", on);
}

double slackPercent()
{
    return std::clamp(QSettings().value("preferences/slackPercent", 20.0).toDouble(), 0.0, 500.0);
}

void setSlackPercent(double percent)
{
    QSettings().setValue("preferences/slackPercent", std::clamp(percent, 0.0, 500.0));
}

double slackMinMm()
{
    return std::clamp(QSettings().value("preferences/slackMinMm", 152.4).toDouble(), 0.0, 10000.0);
}

void setSlackMinMm(double mm)
{
    QSettings().setValue("preferences/slackMinMm", std::clamp(mm, 0.0, 10000.0));
}

calc::ProblemOptions problemOptions()
{
    return calc::ProblemOptions{slackWarning(), slackPercent(), slackMinMm()};
}

int newWireSpacing()
{
    bool ok = false;
    const int steps = QSettings().value(kNewWireSpacingKey, 1).toInt(&ok);
    return ok && steps >= 0 && steps <= kMaxNewWireSpacing ? steps : 1;
}

void setNewWireSpacing(int steps)
{
    QSettings().setValue(kNewWireSpacingKey, steps);
}

int maxIdents()
{
    bool ok = false;
    const int count = QSettings().value(kMaxIdentsKey, Settings{}.maxIdents).toInt(&ok);
    return ok && count >= 1 && count <= kMaxIdentsPerEnd ? count : Settings{}.maxIdents;
}

void setMaxIdents(int count)
{
    QSettings().setValue(kMaxIdentsKey, count);
}

QString currency()
{
    return QSettings().value(kCurrencyKey, QLocale().currencySymbol()).toString();
}

void setCurrency(const QString &sign)
{
    QSettings().setValue(kCurrencyKey, sign.trimmed());
}

PanInput panInput()
{
    const QString value = QSettings().value(kPanInputKey).toString();
    if (value == QLatin1String("right"))
        return PanInput::RightDrag;
    if (value == QLatin1String("space"))
        return PanInput::SpaceDrag;
    return PanInput::MiddleDrag;
}

void setPanInput(PanInput input)
{
    const char *value = input == PanInput::RightDrag ? "right" : input == PanInput::SpaceDrag ? "space" : "middle";
    QSettings().setValue(kPanInputKey, QString::fromLatin1(value));
}

WireColorDisplay wireColorDisplay()
{
    const QString value = QSettings().value(kWireColorDisplayKey).toString();
    if (value == QLatin1String("off"))
        return WireColorDisplay::Off;
    if (value == QLatin1String("rows"))
        return WireColorDisplay::TintedRows;
    return WireColorDisplay::Swatch;
}

void setWireColorDisplay(WireColorDisplay display)
{
    const char *value = display == WireColorDisplay::Off          ? "off"
                        : display == WireColorDisplay::TintedRows ? "rows"
                                                                  : "swatch";
    QSettings().setValue(kWireColorDisplayKey, QString::fromLatin1(value));
}

int bomTextSize()
{
    return textSize(kBomTextSizeKey);
}

void setBomTextSize(int points)
{
    setTextSize(kBomTextSizeKey, points);
}

int bomWindowTextSize()
{
    return textSize(kBomWindowTextSizeKey);
}

void setBomWindowTextSize(int points)
{
    setTextSize(kBomWindowTextSizeKey, points);
}

int pinoutTextSize()
{
    return textSize(kPinoutTextSizeKey);
}

void setPinoutTextSize(int points)
{
    setTextSize(kPinoutTextSizeKey, points);
}

int pinoutWindowTextSize()
{
    return textSize(kPinoutWindowTextSizeKey);
}

void setPinoutWindowTextSize(int points)
{
    setTextSize(kPinoutWindowTextSizeKey, points);
}

bool wheelPans()
{
    return QSettings().value(kWheelPansKey, false).toBool();
}

void setWheelPans(bool pans)
{
    QSettings().setValue(kWheelPansKey, pans);
}

bool circuitSuggestions()
{
    return QSettings().value(kCircuitSuggestionsKey, false).toBool();
}

void setCircuitSuggestions(bool on)
{
    QSettings().setValue(kCircuitSuggestionsKey, on);
}

bool alwaysShowPanels()
{
    return QSettings().value(kAlwaysShowPanelsKey, false).toBool();
}

void setAlwaysShowPanels(bool on)
{
    QSettings().setValue(kAlwaysShowPanelsKey, on);
}

bool checkParts()
{
    return QSettings().value(kCheckPartsKey, true).toBool();
}

void setCheckParts(bool on)
{
    QSettings().setValue(kCheckPartsKey, on);
}

QString titleBlockLogoPath()
{
    return QSettings().value(QLatin1StringView(kTitleBlockLogoKey)).toString();
}

void setTitleBlockLogoPath(const QString &path)
{
    QSettings().setValue(QLatin1StringView(kTitleBlockLogoKey), path.trimmed());
}

QString companyName()
{
    return QSettings().value(QLatin1StringView(kCompanyNameKey)).toString().trimmed();
}

void setCompanyName(const QString &name)
{
    QSettings().setValue(QLatin1StringView(kCompanyNameKey), name.trimmed());
}

QString titleBlockText()
{
    return QSettings().value(QLatin1StringView(kTitleBlockTextKey)).toString();
}

void setTitleBlockText(const QString &text)
{
    QSettings().setValue(QLatin1StringView(kTitleBlockTextKey), text);
}

bool rememberColumnWidths()
{
    return QSettings().value(kRememberColumnWidthsKey, false).toBool();
}

void setRememberColumnWidths(bool on)
{
    QSettings().setValue(kRememberColumnWidthsKey, on);
}

QStringList circuitSuggestionDefaults()
{
    const QSettings settings;
    if (settings.contains(kCircuitSuggestionDefaultsKey))
        return settings.value(kCircuitSuggestionDefaultsKey).toStringList();
    return {QStringLiteral("12V+"), QStringLiteral("5V+"), QStringLiteral("GND"), Tr::tr("Sensor GND"),
            Tr::tr("Unused")};
}

void setCircuitSuggestionDefaults(const QStringList &texts)
{
    QSettings().setValue(kCircuitSuggestionDefaultsKey, texts);
}

QStringList circuitSuggestionsFor(const Harness &harness)
{
    if (!circuitSuggestions())
        return {};
    QStringList used;
    for (const Connector &c : harness.connectors) {
        for (const Pin &p : c.pins)
            if (namesCircuit(p.circuitText))
                used << p.circuitText;
    }
    for (const Wire &w : harness.wires)
        used << w.name;
    used.sort(Qt::CaseInsensitive);
    QStringList result;
    QSet<QString> seen;
    for (const QStringList &list : {circuitSuggestionDefaults(), used}) {
        for (const QString &raw : list) {
            const QString text = raw.trimmed();
            if (text.isEmpty() || seen.contains(text.toCaseFolded()))
                continue;
            seen.insert(text.toCaseFolded());
            result << text;
        }
    }
    return result;
}

} // namespace tbh::app::preferences
