// SPDX-License-Identifier: GPL-3.0-or-later
#include "savedialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStandardPaths>

#include <algorithm>

namespace NanoScanStudio {
namespace {

using namespace Qt::StringLiterals;
using ImageExport::Depth;
using ImageExport::Format;

constexpr int PdfFormat = int(Format::Jpeg) + 1;

int formatForSuffix(const QString &suffix)
{
    if (suffix == "png"_L1)
        return int(Format::Png);
    if (suffix == "tif"_L1 || suffix == "tiff"_L1)
        return int(Format::Tiff);
    if (suffix == "jpg"_L1 || suffix == "jpeg"_L1)
        return int(Format::Jpeg);
    if (suffix == "pdf"_L1)
        return PdfFormat;
    return -1;
}

QLatin1String extension(int format)
{
    switch (format) {
    case int(Format::Png): return ".png"_L1;
    case int(Format::Tiff): return ".tiff"_L1;
    case int(Format::Jpeg): return ".jpg"_L1;
    case PdfFormat: return ".pdf"_L1;
    }
    return {};
}

} // namespace

SavePreferences savePreferences()
{
    QSettings settings;
    settings.beginGroup(u"ImageExport"_s);
    SavePreferences result;
    const auto documents = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const auto folder = settings.value(u"folder"_s, documents).toString();
    result.folder = QFileInfo(folder).isDir() ? folder : QDir::homePath();
    auto &options = result.options;
    const int format = settings.value(u"format"_s, int(Format::Png)).toInt();
    if (format >= int(Format::Png) && format <= int(Format::Jpeg))
        options.format = static_cast<Format>(format);
    if (settings.value(u"depth"_s).toInt() == int(Depth::EightBit))
        options.depth = Depth::EightBit;
    options.pngCompression = qBound(0, settings.value(u"pngCompression"_s, options.pngCompression).toInt(), 9);
    options.tiffCompressed = settings.value(u"tiffCompressed"_s, options.tiffCompressed).toBool();
    options.jpegQuality = qBound(1, settings.value(u"jpegQuality"_s, options.jpegQuality).toInt(), 100);
    options.keepProfile = settings.value(u"keepProfile"_s, options.keepProfile).toBool();
    result.pdf = settings.value(u"pdf"_s, false).toBool();
    result.pdfJpeg = settings.value(u"pdfJpeg"_s, false).toBool();
    return result;
}

void setSavePreferences(const SavePreferences &preferences)
{
    const auto &options = preferences.options;
    QSettings settings;
    settings.beginGroup(u"ImageExport"_s);
    settings.setValue(u"folder"_s, preferences.folder);
    settings.setValue(u"format"_s, int(options.format));
    settings.setValue(u"depth"_s, int(options.depth));
    settings.setValue(u"pngCompression"_s, options.pngCompression);
    settings.setValue(u"tiffCompressed"_s, options.tiffCompressed);
    settings.setValue(u"jpegQuality"_s, options.jpegQuality);
    settings.setValue(u"keepProfile"_s, options.keepProfile);
    settings.setValue(u"pdf"_s, preferences.pdf);
    settings.setValue(u"pdfJpeg"_s, preferences.pdfJpeg);
}

SaveDialog::SaveDialog(Capture::PageRef page, QWidget *parent)
    : SaveDialog(QList<PdfExport::Page>{{std::move(page), 0}}, false, parent)
{
}

SaveDialog::SaveDialog(QList<PdfExport::Page> pages, QWidget *parent)
    : SaveDialog(std::move(pages), true, parent)
{
}

SaveDialog::SaveDialog(QList<PdfExport::Page> pages, bool document, QWidget *parent)
    : QDialog(parent), m_pages(std::move(pages)), m_document(document),
      m_hasProfile(std::ranges::any_of(m_pages, [](const auto &page) { return !page.source->iccProfile().isEmpty(); }))
{
    setObjectName(u"saveScanDialog"_s);
    setWindowTitle(document ? tr("Save PDF document") : tr("Save scan"));
    auto *form = new QFormLayout(this);
    auto *folderRow = new QWidget(this);
    auto *folderLayout = new QHBoxLayout(folderRow);
    folderLayout->setContentsMargins(0, 0, 0, 0);

    const auto preferences = savePreferences();
    const auto &defaults = preferences.options;
    const bool computed = std::ranges::any_of(m_pages, [](const auto &page) { return page.source->multiSampling().has_value(); });
    m_folder = new QLineEdit(preferences.folder, folderRow);
    m_folder->setObjectName(u"exportFolder"_s);
    auto *browse = new QPushButton(tr("Browse…"), folderRow);
    folderLayout->addWidget(m_folder, 1);
    folderLayout->addWidget(browse);
    form->addRow(tr("Destination folder"), folderRow);
    m_folder->setAccessibleName(tr("Destination folder"));
    connect(browse, &QPushButton::clicked, this, [this] {
        const auto folder = QFileDialog::getExistingDirectory(this, tr("Choose destination folder"), m_folder->text());
        if (!folder.isEmpty())
            m_folder->setText(folder);
    });

    m_name = new QLineEdit(document ? tr("Document") : tr("Scan"), this);
    m_name->setObjectName(u"exportName"_s);
    form->addRow(tr("File name"), m_name);
    m_format = new QComboBox(this);
    m_format->setObjectName(u"exportFormat"_s);
    m_preferredImageFormat = computed && defaults.format == Format::Jpeg ? Format::Png : defaults.format;
    if (!document) {
        m_format->addItem(u"PNG"_s, int(Format::Png));
        m_format->addItem(u"TIFF"_s, int(Format::Tiff));
        m_format->addItem(u"JPEG"_s, int(Format::Jpeg));
    }
    m_format->addItem(u"PDF"_s, PdfFormat);
    m_format->setCurrentIndex(m_format->findData(document || preferences.pdf ? PdfFormat : int(m_preferredImageFormat)));
    m_format->setEnabled(!document);
    m_name->setText(m_name->text() + extension(m_format->currentData().toInt()));
    form->addRow(tr("Format"), m_format);

    m_pngCompression = new QSpinBox(this);
    m_pngCompression->setObjectName(u"pngCompression"_s);
    m_pngCompression->setRange(0, 9);
    m_pngCompression->setValue(defaults.pngCompression);
    form->addRow(tr("PNG compression"), m_pngCompression);

    m_tiffCompression = new QComboBox(this);
    m_tiffCompression->setObjectName(u"tiffCompression"_s);
    m_tiffCompression->addItem(tr("Uncompressed"), false);
    m_tiffCompression->addItem(tr("Lossless (Deflate)"), true);
    m_tiffCompression->setCurrentIndex(defaults.tiffCompressed ? 1 : 0);
    form->addRow(tr("TIFF compression"), m_tiffCompression);

    m_pdfCompression = new QComboBox(this);
    m_pdfCompression->setObjectName(u"pdfCompression"_s);
    m_pdfCompression->addItem(tr("Lossless (Deflate)"), false);
    m_pdfCompression->addItem(tr("JPEG (lossy)"), true);
    m_pdfCompression->setCurrentIndex(!computed && preferences.pdfJpeg ? 1 : 0);
    form->addRow(tr("PDF compression"), m_pdfCompression);

    m_missingDpi = new QDoubleSpinBox(this);
    m_missingDpi->setObjectName(u"pdfMissingDpi"_s);
    m_missingDpi->setDecimals(3);
    m_missingDpi->setRange(0, 1000000);
    m_missingDpi->setSpecialValueText(tr("Enter DPI"));
    m_missingDpi->setSuffix(tr(" dpi"));
    form->addRow(tr("DPI for unknown axes"), m_missingDpi);

    m_jpegQuality = new QSpinBox(this);
    m_jpegQuality->setObjectName(u"jpegQuality"_s);
    m_jpegQuality->setRange(1, 100);
    m_jpegQuality->setValue(defaults.jpegQuality);
    form->addRow(tr("JPEG quality"), m_jpegQuality);

    m_depth = new QComboBox(this);
    m_depth->setObjectName(u"exportDepth"_s);
    m_preferredDepth = computed ? Depth::Native : defaults.depth;
    form->addRow(tr("Output bit depth"), m_depth);

    m_keepProfile = new QCheckBox(tr("Keep the embedded ICC profile"), this);
    m_keepProfile->setObjectName(u"keepProfile"_s);
    m_keepProfile->setChecked(m_hasProfile && (computed || defaults.keepProfile));
    m_keepProfile->setVisible(m_hasProfile);
    form->addRow(m_keepProfile);

    m_notice = new QLabel(this);
    m_notice->setObjectName(u"exportNotice"_s);
    m_notice->setTextFormat(Qt::PlainText);
    m_notice->setWordWrap(true);
    form->addRow(m_notice);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    m_save = buttons->button(QDialogButtonBox::Save);
    m_save->setText(tr("Save"));
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("Cancel"));
    connect(buttons, &QDialogButtonBox::accepted, this, &SaveDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &SaveDialog::reject);
    form->addRow(buttons);

    connect(m_format, &QComboBox::currentIndexChanged, this, [this] {
        if (!pdfSelected())
            m_preferredImageFormat = static_cast<Format>(m_format->currentData().toInt());
        if (formatForSuffix(QFileInfo(m_name->text()).suffix().toLower()) >= 0)
            m_name->setText(fileName());
        updateOptions();
    });
    connect(m_depth, &QComboBox::currentIndexChanged, this, [this] {
        m_preferredDepth = static_cast<Depth>(m_depth->currentData().toInt());
        updateOptions();
    });
    connect(m_pdfCompression, &QComboBox::currentIndexChanged, this, &SaveDialog::updateOptions);
    connect(m_missingDpi, &QDoubleSpinBox::valueChanged, this, &SaveDialog::updateOptions);
    updateOptions();
    m_name->setFocus();
    m_name->setSelection(0, m_name->text().lastIndexOf(u'.'));
}

ImageExport::Options SaveDialog::options() const
{
    return {m_preferredImageFormat,
            static_cast<Depth>(m_depth->currentData().toInt()),
            m_pngCompression->value(), m_tiffCompression->currentData().toBool(),
            m_jpegQuality->value(), m_keepProfile->isChecked()};
}

bool SaveDialog::pdfSelected() const
{
    return m_format->currentData().toInt() == PdfFormat;
}

PdfExport::Options SaveDialog::pdfOptions() const
{
    const auto dpi = m_missingDpi->value();
    return {m_pdfCompression->currentData().toBool(), m_jpegQuality->value(), m_keepProfile->isChecked(),
            dpi > 0 ? std::optional(dpi) : std::nullopt};
}

void SaveDialog::updateOptions()
{
    auto selected = options();
    const auto format = selected.format;
    const bool pdf = pdfSelected();
    auto *form = static_cast<QFormLayout *>(layout());
    form->setRowVisible(m_pngCompression, !pdf && format == Format::Png);
    form->setRowVisible(m_tiffCompression, !pdf && format == Format::Tiff);
    form->setRowVisible(m_jpegQuality, pdf ? pdfOptions().jpeg : format == Format::Jpeg);
    form->setRowVisible(m_pdfCompression, pdf);
    form->setRowVisible(m_depth, !pdf);
    if (pdf) {
        const auto plan = PdfExport::plan(m_pages, pdfOptions());
        form->setRowVisible(m_missingDpi, plan.missingDpiPages > 0);
        QStringList notices;
        if (plan.missingDpiPages)
            notices.append(tr("Enter a resolution for the PDF page dimensions wherever scan DPI is missing."));
        if (pdfOptions().jpeg)
            notices.append(tr("JPEG compression is lossy."));
        if (plan.reducedPages)
            notices.append(tr("JPEG will reduce 16-bit samples to 8 bits per channel."));
        if (plan.expandedPages)
            notices.append(tr("JPEG will store 1-bit samples as 8-bit values."));
        if (plan.error == ImageExport::Error::SizeLimit)
            notices.append(tr("A page exceeds the size limit for these PDF settings."));
        m_notice->setText(notices.join(u'\n'));
        m_notice->setVisible(!notices.isEmpty());
        m_save->setEnabled(plan.error == ImageExport::Error::None);
        return;
    }
    form->setRowVisible(m_missingDpi, false);

    selected.depth = Depth::Native;
    const auto &page = *m_pages.front().source;
    const auto native = ImageExport::plan(page, selected);
    const bool depthChoice = native.sourceDepth != 8 && native.outputDepth == native.sourceDepth;
    const QSignalBlocker block(m_depth);
    m_depth->clear();
    auto depthLabel = tr("%1 bit per channel").arg(native.outputDepth);
    if (native.outputDepth == native.sourceDepth)
        depthLabel = page.multiSampling() ? tr("Result precision (%1 bit per channel)").arg(native.outputDepth)
                                          : tr("Native (%1 bit per channel)").arg(native.outputDepth);
    m_depth->addItem(depthLabel, int(Depth::Native));
    if (depthChoice) {
        m_depth->addItem(tr("8 bit per channel"), int(Depth::EightBit));
        m_depth->setCurrentIndex(m_depth->findData(int(m_preferredDepth)));
    }
    m_depth->setEnabled(depthChoice);

    const auto plan = ImageExport::plan(page, options());
    QStringList notices;
    if (format == Format::Jpeg)
        notices.append(tr("JPEG compression is lossy."));
    if (plan.outputDepth < plan.sourceDepth)
        notices.append(tr("Saving will reduce the precision from %1 to %2 bits per channel.")
                           .arg(plan.sourceDepth).arg(plan.outputDepth));
    if (plan.outputDepth > plan.sourceDepth)
        notices.append(tr("The file will store 1-bit samples as 8-bit values. The original black and white levels are preserved."));
    if (plan.omitsResolution)
        notices.append(tr("This format cannot store the available resolution values."));
    if (plan.error == ImageExport::Error::SizeLimit)
        notices.append(tr("This image exceeds the size limit for these export settings."));
    m_notice->setText(notices.join(u'\n'));
    m_notice->setVisible(!notices.isEmpty());
    m_save->setEnabled(plan.error == ImageExport::Error::None);
}

QString SaveDialog::fileName() const
{
    const auto name = m_name->text().trimmed();
    const auto suffix = QFileInfo(name).suffix();
    const auto namedFormat = formatForSuffix(suffix.toLower());
    const auto outputFormat = m_format->currentData().toInt();
    if (namedFormat == outputFormat)
        return name;
    return (namedFormat >= 0 ? name.chopped(suffix.size() + 1) : name) + extension(outputFormat);
}

void SaveDialog::accept()
{
    const auto folder = m_folder->text().trimmed();
    const auto name = m_name->text().trimmed();
    if (!QDir::isAbsolutePath(folder) || !QFileInfo(folder).isDir()
        || name.isEmpty() || name == "."_L1 || name == ".."_L1 || name.contains(u'/') || name.contains(u'\0')) {
        QMessageBox::warning(this, tr("Invalid destination"), tr("Choose an existing folder and enter a valid file name."));
        return;
    }
    auto selected = options();
    const auto error = pdfSelected() ? PdfExport::plan(m_pages, pdfOptions()).error
                                     : ImageExport::plan(*m_pages.front().source, selected).error;
    if (error != ImageExport::Error::None)
        return;
    const auto destination = ImageExport::inspectDestination(QDir(folder).absoluteFilePath(fileName()));
    if (!destination) {
        QMessageBox::warning(this, tr("Invalid destination"), tr("The destination must be a regular file or a new file name."));
        return;
    }
    if (destination->existingFile) {
        QMessageBox box(QMessageBox::Warning, tr("Replace file?"),
                        tr("A file with this name already exists. Replace it?"), QMessageBox::Cancel, this);
        auto *replace = box.addButton(tr("Replace"), QMessageBox::DestructiveRole);
        box.setDefaultButton(QMessageBox::Cancel);
        box.exec();
        if (box.clickedButton() != replace)
            return;
    }
    m_destination = *destination;
    selected.depth = m_preferredDepth;
    const auto old = savePreferences();
    if (!m_hasProfile)
        selected.keepProfile = old.options.keepProfile;
    setSavePreferences({folder, selected, m_document ? old.pdf : pdfSelected(), pdfOptions().jpeg});
    QDialog::accept();
}

} // namespace NanoScanStudio
