// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "imageexport.h"
#include "pdfexport.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;

namespace NanoScanStudio {

struct SavePreferences
{
    QString folder;
    ImageExport::Options options;
    bool pdf = false;
    bool pdfJpeg = false;
};

SavePreferences savePreferences();
void setSavePreferences(const SavePreferences &preferences);

class SaveDialog final : public QDialog
{
    Q_OBJECT

public:
    explicit SaveDialog(Capture::PageRef page, QWidget *parent = nullptr);
    explicit SaveDialog(QList<PdfExport::Page> pages, QWidget *parent = nullptr);
    ImageExport::Options options() const;
    PdfExport::Options pdfOptions() const;
    bool pdfSelected() const;
    const ImageExport::Destination &destination() const { return m_destination; }

private:
    SaveDialog(QList<PdfExport::Page> pages, bool document, QWidget *parent);
    void accept() override;
    void updateOptions();
    QString fileName() const;

    QList<PdfExport::Page> m_pages;
    bool m_document;
    bool m_hasProfile;
    ImageExport::Destination m_destination;
    QLineEdit *m_folder;
    QLineEdit *m_name;
    QComboBox *m_format;
    QComboBox *m_depth;
    QSpinBox *m_pngCompression;
    QComboBox *m_tiffCompression;
    QComboBox *m_pdfCompression;
    QDoubleSpinBox *m_missingDpi;
    QSpinBox *m_jpegQuality;
    QCheckBox *m_keepProfile;
    QLabel *m_notice;
    QPushButton *m_save;
    ImageExport::Depth m_preferredDepth = ImageExport::Depth::Native;
    ImageExport::Format m_preferredImageFormat = ImageExport::Format::Png;
};

} // namespace NanoScanStudio
