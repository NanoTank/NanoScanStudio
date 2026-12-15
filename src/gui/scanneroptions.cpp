// SPDX-License-Identifier: GPL-3.0-or-later
#include "scanneroptions.h"

#include "scannersession.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSet>
#include <QSignalBlocker>
#include <QToolTip>
#include <QVBoxLayout>

#include <cmath>
#include <limits>
#include <utility>

namespace NanoScanStudio {
namespace {

using namespace Qt::StringLiterals;

constexpr qint64 MinWord = std::numeric_limits<qint32>::min();
constexpr qint64 MaxWord = std::numeric_limits<qint32>::max();
constexpr int FixedScale = 1 << 16;

QLocale valueLocale()
{
    QLocale locale;
    locale.setNumberOptions(QLocale::OmitGroupSeparator | QLocale::RejectGroupSeparator);
    return locale;
}

QString displayString(const QString &wire)
{
    const auto bytes = wire.toLatin1();
    return QByteArrayView(bytes).isValidUtf8() ? QString::fromUtf8(bytes) : wire;
}

bool groupNamed(const QJsonObject &option, QLatin1StringView name)
{
    return option.value("name"_L1).toString().compare(name, Qt::CaseInsensitive) == 0
        || option.value("title"_L1).toString().trimmed().compare(name, Qt::CaseInsensitive) == 0;
}

QString optionTitle(const QJsonObject &option)
{
    // Standard SANE option identifiers, independent of the backend's locale and labels.
    static constexpr std::pair<QLatin1StringView, const char *> titles[]{
        {"standard"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Standard settings")},
        {"geometry"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Geometry")},
        {"enhancement"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Image enhancement")},
        {"advanced"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Advanced settings")},
        {"sensors"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Sensors")},
        {"preview"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Preview")},
        {"preview-in-gray"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Grayscale preview")},
        {"depth"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Bit depth")},
        {"mode"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Color mode")},
        {"speed"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Scan speed")},
        {"source"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Source")},
        {"backtrack"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Allow backtracking")},
        {"tl-x"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Left edge")},
        {"tl-y"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Top edge")},
        {"br-x"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Right edge")},
        {"br-y"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Bottom edge")},
        {"resolution"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Resolution")},
        {"x-resolution"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Horizontal resolution")},
        {"y-resolution"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Vertical resolution")},
        {"page-width"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Page width")},
        {"page-height"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Page height")},
        {"custom-gamma"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Custom gamma")},
        {"gamma-table"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Gamma table")},
        {"red-gamma-table"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Red gamma table")},
        {"green-gamma-table"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Green gamma table")},
        {"blue-gamma-table"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Blue gamma table")},
        {"brightness"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Brightness")},
        {"contrast"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Contrast")},
        {"grain"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Grain size")},
        {"halftoning"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Halftoning")},
        {"black-level"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Black level")},
        {"white-level"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "White level")},
        {"white-level-r"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Red white level")},
        {"white-level-g"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Green white level")},
        {"white-level-b"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Blue white level")},
        {"shadow"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Shadow")},
        {"shadow-r"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Red shadow")},
        {"shadow-g"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Green shadow")},
        {"shadow-b"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Blue shadow")},
        {"highlight"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Highlight")},
        {"highlight-r"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Red highlight")},
        {"highlight-g"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Green highlight")},
        {"highlight-b"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Blue highlight")},
        {"hue"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Hue")},
        {"saturation"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Saturation")},
        {"filename"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "File name")},
        {"halftone-size"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Halftone size")},
        {"halftone-pattern"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Halftone pattern")},
        {"resolution-bind"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Link axis resolutions")},
        {"negative"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Negative")},
        {"quality-cal"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Quality calibration")},
        {"double-res"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Double resolution")},
        {"rgb-bind"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Link color channels")},
        {"threshold"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Threshold")},
        {"analog-gamma"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Analog gamma")},
        {"analog-gamma-r"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Red analog gamma")},
        {"analog-gamma-g"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Green analog gamma")},
        {"analog-gamma-b"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Blue analog gamma")},
        {"analog-gamma-bind"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Link analog gamma")},
        {"warmup"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Warm-up")},
        {"cal-exposure-time"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Calibration exposure time")},
        {"cal-exposure-time-r"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Red calibration exposure time")},
        {"cal-exposure-time-g"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Green calibration exposure time")},
        {"cal-exposure-time-b"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Blue calibration exposure time")},
        {"scan-exposure-time"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Scan exposure time")},
        {"scan-exposure-time-r"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Red scan exposure time")},
        {"scan-exposure-time-g"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Green scan exposure time")},
        {"scan-exposure-time-b"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Blue scan exposure time")},
        {"select-exposure-time"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Select exposure time")},
        {"cal-lamp-density"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Calibration lamp intensity")},
        {"scan-lamp-density"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Scan lamp intensity")},
        {"select-lamp-density"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Select lamp intensity")},
        {"lamp-off-at-exit"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Turn lamp off on exit")},
        {"focus"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Focus")},
        {"autofocus"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Autofocus")},
        {"infra-red"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Infrared")},
        {"scan"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Scan")},
        {"email"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Email")},
        {"fax"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Fax")},
        {"copy"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Copy")},
        {"pdf"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "PDF")},
        {"cancel"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Cancel")},
        {"page-loaded"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Page loaded")},
        {"cover-open"_L1, QT_TRANSLATE_NOOP("NanoScanStudio::ScannerOptions", "Cover open")},
    };
    const auto name = option.value("name"_L1).toString();
    for (const auto &[id, title] : titles)
        if (name == id)
            return QCoreApplication::translate("NanoScanStudio::ScannerOptions", title);
    const auto title = option.value("title"_L1).toString();
    return title.isEmpty() ? displayString(name) : title;
}

QString wordText(qint64 word, bool fixed)
{
    const auto locale = valueLocale();
    if (!fixed)
        return locale.toString(word);
    auto text = locale.toString(double(word) / FixedScale, 'f', 5);
    if (text.contains(locale.decimalPoint())) {
        while (text.endsWith(locale.zeroDigit()))
            text.chop(locale.zeroDigit().size());
        if (text.endsWith(locale.decimalPoint()))
            text.chop(locale.decimalPoint().size());
    }
    return text;
}

std::optional<qint64> parseWord(const QString &text, const QJsonObject &option)
{
    bool ok = false;
    qint64 value;
    if (option.value("type"_L1).toString() == "fixed"_L1) {
        const double scaled = valueLocale().toDouble(text.trimmed(), &ok) * FixedScale;
        if (!ok || !std::isfinite(scaled) || scaled < MinWord - 0.5 || scaled > MaxWord + 0.5)
            return {};
        value = qRound64(scaled);
    } else {
        value = valueLocale().toLongLong(text.trimmed(), &ok);
    }
    if (!ok || value < MinWord || value > MaxWord)
        return {};
    const auto constraint = option.value("constraint"_L1).toObject();
    const auto kind = constraint.value("kind"_L1).toString();
    if (kind == "range"_L1) {
        const qint64 min = constraint.value("min"_L1).toInteger();
        const qint64 max = constraint.value("max"_L1).toInteger();
        const qint64 step = constraint.value("quant"_L1).toInteger();
        if (value < min || value > max || (step > 0 && (value - min) % step != 0))
            return {};
    } else if (kind == "words"_L1 && !constraint.value("values"_L1).toArray().contains(QJsonValue(value))) {
        return {};
    }
    return value;
}

void setupForm(QFormLayout *form)
{
    form->setContentsMargins(0, 0, 0, 0);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    form->setLabelAlignment(Qt::AlignLeading | Qt::AlignVCenter);
}

void plainTooltip(QWidget *widget, const QString &text)
{
    if (!text.isEmpty())
        widget->setToolTip(u"<qt>"_s + text.toHtmlEscaped().replace(u'\n', u"<br>"_s) + u"</qt>"_s);
}

} // namespace

ScannerOptions::ScannerOptions(ScannerSession &session, QFormLayout *basic, QWidget *advanced,
                               QWidget *geometrySettings, QObject *parent)
    : QObject(parent), m_session(session), m_basic(basic), m_advanced(advanced), m_geometrySettings(geometrySettings),
      m_firstRow(basic->rowCount())
{
    auto *layout = new QVBoxLayout(m_advanced);
    layout->setContentsMargins(8, 6, 8, 6);
    connect(&m_session, &ScannerSession::optionsChanged, this, &ScannerOptions::rebuild, Qt::QueuedConnection);
    connect(&m_session, &ScannerSession::changed, this, &ScannerOptions::updateAvailability);
    rebuild();
}

void ScannerOptions::setAdvancedVisible(bool visible)
{
    m_expanded = visible;
    m_advanced->setVisible(visible);
    if (visible && !m_advancedContents)
        rebuildAdvanced();
}

void ScannerOptions::addBasic(const QString &label, QWidget *field)
{
    m_basic->insertRow(m_firstRow + m_basicRows++, label, field);
}

void ScannerOptions::rebuild()
{
    m_passes = nullptr;
    while (m_basicRows > 0) {
        m_basic->removeRow(m_firstRow);
        --m_basicRows;
    }

    const auto records = m_session.snapshot().value("options"_L1).toArray();
    const std::pair<QLatin1StringView, QString> primary[]{
        {"source"_L1, tr("Source")}, {"resolution"_L1, tr("Resolution")},
        {"x-resolution"_L1, tr("Horizontal resolution")}, {"y-resolution"_L1, tr("Vertical resolution")},
        {"mode"_L1, tr("Color mode")}, {"depth"_L1, tr("Bit depth")},
    };
    for (const auto &[name, label] : primary) {
        if (name == "depth"_L1) {
            m_passes = new QComboBox;
            m_passes->setObjectName(u"scanPasses"_s);
            for (const int passes : {1, 3, 5})
                m_passes->addItem(QLocale().toString(passes), passes);
            m_passes->setToolTip(tr("Repeat a grayscale or color flatbed scan and average the aligned images. Keep the original in place."));
            addBasic(tr("Scan passes"), m_passes);
            connect(m_passes, &QComboBox::activated, this, [this](int index) {
                m_session.setScanPasses(m_passes->itemData(index).toInt());
            });
        }
        if (records.isEmpty()) {
            if (name == "x-resolution"_L1 || name == "y-resolution"_L1)
                continue;
            auto *placeholder = new QComboBox;
            placeholder->setPlaceholderText(u"—"_s);
            placeholder->setMinimumContentsLength(8);
            placeholder->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            placeholder->setToolTip(tr("Connect a scanner to read its settings."));
            placeholder->setEnabled(false);
            addBasic(label, placeholder);
            continue;
        }
        for (const auto &entry : records) {
            const auto option = entry.toObject();
            if (option.value("name"_L1).toString() != name || !option.value("active"_L1).toBool()
                || (name == "depth"_L1 && !option.value("writable"_L1).toBool()))
                continue;
            addBasic(label, editor(option, label));
            break;
        }
    }

    if (m_advancedContents) {
        m_geometrySettings->setParent(m_advanced);
        delete m_advancedContents;
        m_advancedContents = nullptr;
    }
    if (m_expanded)
        rebuildAdvanced();
    updateAvailability();
}

void ScannerOptions::rebuildAdvanced()
{
    m_advancedContents = new QWidget(m_advanced);
    m_advanced->layout()->addWidget(m_advancedContents);
    auto *form = new QFormLayout(m_advancedContents);
    setupForm(form);
    const auto records = m_session.snapshot().value("options"_L1).toArray();
    QSet<int> basicIndices;
    for (int i = 0; i < m_basicRows; ++i) {
        const auto *widget = m_basic->itemAt(m_firstRow + i, QFormLayout::FieldRole)->widget();
        if (widget->property("optionIndex").isValid())
            basicIndices.insert(widget->property("optionIndex").toInt());
    }

    const auto heading = [form](const QString &title) {
        auto *label = new QLabel(title);
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        auto font = label->font();
        font.setBold(true);
        label->setFont(font);
        form->addRow(label);
    };
    const auto addGeometrySettings = [&] {
        heading(tr("Geometry"));
        form->addRow(m_geometrySettings);
        m_geometrySettings->show();
    };
    QString group;
    bool geometryAdded = false;
    for (const auto &entry : records) {
        const auto option = entry.toObject();
        const int index = option.value("index"_L1).toInt();
        const auto type = option.value("type"_L1).toString();
        if (type == "group"_L1) {
            if (groupNamed(option, "geometry"_L1)) {
                if (!geometryAdded)
                    addGeometrySettings();
                geometryAdded = true;
                group.clear();
            } else {
                group = groupNamed(option, "mode"_L1) ? tr("Mode") : optionTitle(option);
            }
            continue;
        }
        if (!index || basicIndices.contains(index) || !option.value("available"_L1).toBool(true))
            continue;
        if (!group.isEmpty())
            heading(std::exchange(group, {}));
        auto label = optionTitle(option);
        if (label.isEmpty())
            label = tr("Scanner option %1").arg(index);
        auto *caption = new QLabel(label);
        caption->setTextFormat(Qt::PlainText);
        caption->setWordWrap(true);
        form->addRow(caption, editor(option, label));
    }
    if (form->rowCount() == 0) {
        auto *empty = new QLabel(records.isEmpty() ? tr("Connect a scanner to read its settings.")
                                                   : tr("This scanner reports no additional options."));
        empty->setWordWrap(true);
        form->addRow(empty);
    }
    if (!geometryAdded)
        addGeometrySettings();
    updateAvailability();
}

void ScannerOptions::updateAvailability()
{
    const bool ready = m_session.canScan();
    for (int i = 0; i < m_basicRows; ++i)
        m_basic->itemAt(m_firstRow + i, QFormLayout::FieldRole)->widget()->setEnabled(ready);
    if (m_passes) {
        m_passes->setEnabled(ready && m_session.multiScanAvailable());
        m_passes->setCurrentIndex(m_passes->findData(m_session.scanPasses()));
    }
    if (m_advancedContents)
        m_advancedContents->setEnabled(ready || m_session.snapshot().isEmpty());
}

QString ScannerOptions::unitText(const QJsonObject &option) const
{
    const auto unit = option.value("unit"_L1).toString();
    if (unit == "dpi"_L1)
        return tr("dpi");
    if (unit == "pixel"_L1)
        return tr("px");
    if (unit == "bit"_L1)
        return tr("bit");
    if (unit == "mm"_L1)
        return tr("mm");
    if (unit == "percent"_L1)
        return tr("%");
    if (unit == "microsecond"_L1)
        return tr("µs");
    return {};
}

QString ScannerOptions::constraintText(const QJsonObject &option) const
{
    const auto constraint = option.value("constraint"_L1).toObject();
    const auto kind = constraint.value("kind"_L1).toString();
    const bool fixed = option.value("type"_L1).toString() == "fixed"_L1;
    if (kind == "range"_L1) {
        const auto range = tr("Allowed range: %1 to %2").arg(wordText(constraint.value("min"_L1).toInteger(), fixed),
                                                           wordText(constraint.value("max"_L1).toInteger(), fixed));
        const auto step = constraint.value("quant"_L1).toInteger();
        return step > 0 ? range + u'\n' + tr("Step: %1").arg(wordText(step, fixed)) : range;
    }
    if (kind == "words"_L1) {
        QStringList values;
        for (const auto &value : constraint.value("values"_L1).toArray())
            values.append(wordText(value.toInteger(), fixed));
        return tr("Allowed values: %1").arg(values.join(u"; "_s));
    }
    return {};
}

QString ScannerOptions::valueText(const QJsonObject &option, const QJsonValue &value) const
{
    const auto type = option.value("type"_L1).toString();
    if (value.isBool())
        return value.toBool() ? tr("On") : tr("Off");
    if (value.isDouble()) {
        auto text = wordText(value.toInteger(), type == "fixed"_L1);
        const auto unit = unitText(option);
        return unit.isEmpty() ? text : tr("%1 %2").arg(text, unit);
    }
    if (value.isString()) {
        const auto name = option.value("name"_L1).toString();
        const auto text = displayString(value.toString());
        if (name == "mode"_L1) {
            if (text.compare("color"_L1, Qt::CaseInsensitive) == 0)
                return tr("Color");
            if (text.compare("gray"_L1, Qt::CaseInsensitive) == 0)
                return tr("Grayscale");
            if (text.compare("lineart"_L1, Qt::CaseInsensitive) == 0)
                return tr("Line art");
        } else if (name == "source"_L1) {
            if (text.compare("flatbed"_L1, Qt::CaseInsensitive) == 0)
                return tr("Flatbed");
            if (text.compare("automatic document feeder"_L1, Qt::CaseInsensitive) == 0)
                return tr("Automatic document feeder");
        }
        return text;
    }
    return tr("Unavailable");
}

QWidget *ScannerOptions::editor(const QJsonObject &option, const QString &label)
{
    const int generation = m_session.snapshot().value("generation"_L1).toInt();
    const Device::OptionReference ref{m_session.sessionId(), generation, option.value("index"_L1).toInt()};
    const auto type = option.value("type"_L1).toString();
    const auto value = option.value("value"_L1);
    const auto constraint = option.value("constraint"_L1).toObject();
    const auto kind = constraint.value("kind"_L1).toString();
    const bool numeric = type == "int"_L1 || type == "fixed"_L1;
    const bool array = numeric && option.value("size"_L1).toInt() > int(sizeof(qint32));
    const bool writable = option.value("active"_L1).toBool() && option.value("writable"_L1).toBool();

    auto *row = new QWidget;
    row->setProperty("optionIndex", ref.index);
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    QWidget *field = nullptr;
    const auto name = option.value("name"_L1).toString();

    if (type == "button"_L1) {
        auto *button = new QPushButton(tr("Activate"), row);
        button->setEnabled(writable);
        connect(button, &QPushButton::clicked, this, [this, ref] {
            m_session.changeOption(ref, Device::Action::Activate);
        });
        field = button;
    } else if (array) {
        const int size = option.value("size"_L1).toInt() / int(sizeof(qint32));
        auto *button = new QPushButton(value.isArray() || writable
            ? tr("Values… (%1)").arg(size) : tr("Unavailable"), row);
        button->setEnabled(value.isArray() || writable);
        connect(button, &QPushButton::clicked, this, [this, button, option, ref] {
            openArrayEditor(button, option, ref.generation, ref.session);
        });
        field = button;
    } else if (type == "bool"_L1 || kind == "strings"_L1 || kind == "words"_L1) {
        auto *choice = new QComboBox(row);
        choice->setPlaceholderText(tr("Unavailable"));
        choice->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        choice->setMinimumContentsLength(8);
        choice->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        const auto choices = type == "bool"_L1 ? QJsonArray{false, true} : constraint.value("values"_L1).toArray();
        int accepted = -1;
        for (const QJsonValue candidate : choices) {
            if (candidate == value && accepted < 0)
                accepted = choice->count();
            choice->addItem(valueText(option, candidate), QVariant::fromValue(candidate));
        }
        if (accepted < 0 && !value.isUndefined()) {
            accepted = choice->count();
            choice->addItem(valueText(option, value));
        }
        choice->setCurrentIndex(accepted);
        choice->setEnabled(writable && !choices.isEmpty());
        connect(choice, &QComboBox::activated, this, [this, choice, ref, accepted](int index) {
            const auto input = choice->itemData(index);
            const QSignalBlocker block(choice);
            choice->setCurrentIndex(accepted);
            if (input.isValid() && index != accepted)
                m_session.changeOption(ref, Device::Action::Value, input.value<QJsonValue>());
        });
        field = choice;
    } else if (numeric || type == "string"_L1) {
        auto *entry = new QLineEdit(row);
        const bool fixed = type == "fixed"_L1;
        const auto accepted = numeric ? (value.isDouble() ? wordText(value.toInteger(), fixed) : QString{})
                                     : displayString(value.toString());
        entry->setText(accepted);
        entry->setPlaceholderText(tr("Unavailable"));
        entry->setReadOnly(!writable);
        const auto unit = unitText(option);
        if (!unit.isEmpty())
            layout->addWidget(new QLabel(unit, row));
        if (writable) {
            const int size = option.value("size"_L1).toInt();
            connect(entry, &QLineEdit::editingFinished, this, [this, entry, ref, accepted, numeric, size, option, value] {
                const auto input = entry->text();
                if (input == accepted)
                    return;
                entry->setText(accepted);
                if (numeric) {
                    if (const auto parsed = parseWord(input, option)) {
                        if (QJsonValue(*parsed) != value)
                            m_session.changeOption(ref, Device::Action::Value, *parsed);
                        return;
                    }
                } else {
                    const auto bytes = input.toUtf8();
                    if (bytes.size() < size && !bytes.contains('\0')) {
                        m_session.changeOption(ref, Device::Action::Value, QString::fromLatin1(bytes));
                        return;
                    }
                }
                QToolTip::showText(entry->mapToGlobal(entry->rect().bottomLeft()),
                                   tr("Enter a value supported by the scanner."), entry);
            });
        }
        field = entry;
    } else {
        auto *unavailable = new QLabel(tr("Unavailable"), row);
        unavailable->setEnabled(false);
        field = unavailable;
    }

    layout->insertWidget(0, field, 1);
    field->setObjectName(u"option-"_s + name);
    field->setAccessibleName(label);
    const auto description = option.value("description"_L1).toString();
    const auto limits = array ? QString{} : constraintText(option);
    plainTooltip(field, QStringList{description, limits}.join(u'\n').trimmed());
    return row;
}

void ScannerOptions::openArrayEditor(QWidget *owner, const QJsonObject &option, int generation, const QString &session)
{
    const bool writable = option.value("active"_L1).toBool() && option.value("writable"_L1).toBool();
    const bool fixed = option.value("type"_L1).toString() == "fixed"_L1;
    const int size = option.value("size"_L1).toInt() / int(sizeof(qint32));
    auto *dialog = new QDialog(owner);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(owner->accessibleName());
    dialog->resize(480, 380);
    auto *layout = new QVBoxLayout(dialog);
    auto *hint = new QLabel(tr("One value per line (%1 values).").arg(size), dialog);
    hint->setWordWrap(true);
    layout->addWidget(hint);
    auto *editor = new QPlainTextEdit(dialog);
    editor->setAccessibleName(tr("Scanner option values"));
    editor->setReadOnly(!writable);
    QStringList values;
    for (const auto &value : option.value("value"_L1).toArray())
        values.append(wordText(value.toInteger(), fixed));
    editor->setPlainText(values.join(u'\n'));
    const auto limits = constraintText(option);
    if (!limits.isEmpty())
        plainTooltip(editor, limits);
    layout->addWidget(editor, 1);
    auto *error = new QLabel(dialog);
    error->setWordWrap(true);
    error->hide();
    layout->addWidget(error);
    auto *buttons = new QDialogButtonBox(writable ? QDialogButtonBox::Apply | QDialogButtonBox::Cancel
                                                : QDialogButtonBox::Close, dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    if (auto *apply = buttons->button(QDialogButtonBox::Apply)) {
        const Device::OptionReference ref{session, generation, option.value("index"_L1).toInt()};
        connect(apply, &QPushButton::clicked, dialog, [this, dialog, editor, error, option, ref, size, limits] {
            const auto lines = editor->toPlainText().trimmed().split(u'\n');
            QJsonArray parsed;
            if (lines.size() == size) {
                for (const auto &line : lines) {
                    const auto number = parseWord(line, option);
                    if (!number)
                        break;
                    parsed.append(*number);
                }
            }
            if (parsed.size() != size) {
                error->setText((tr("Enter %1 supported values.").arg(size) + u'\n' + limits).trimmed());
                error->show();
                return;
            }
            dialog->accept();
            if (parsed != option.value("value"_L1).toArray())
                m_session.changeOption(ref, Device::Action::Value, parsed);
        });
    }
    dialog->open();
}

} // namespace NanoScanStudio
