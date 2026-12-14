// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "imageexport.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;

namespace NanoScanStudio {

struct SavePreferences
{
    QString folder;
    ImageExport::Options options;
};

SavePreferences savePreferences();
void setSavePreferences(const SavePreferences &preferences);

class SaveDialog final : public QDialog
{
    Q_OBJECT

public:
    explicit SaveDialog(Capture::PageRef page, QWidget *parent = nullptr);
    ImageExport::Options options() const;
    const ImageExport::Destination &destination() const { return m_destination; }

private:
    void accept() override;
    void updateOptions();
    QString fileName() const;

    Capture::PageRef m_page;
    ImageExport::Destination m_destination;
    QLineEdit *m_folder;
    QLineEdit *m_name;
    QComboBox *m_format;
    QComboBox *m_depth;
    QSpinBox *m_pngCompression;
    QComboBox *m_tiffCompression;
    QSpinBox *m_jpegQuality;
    QCheckBox *m_keepProfile;
    QLabel *m_notice;
    QPushButton *m_save;
    ImageExport::Depth m_preferredDepth = ImageExport::Depth::Native;
};

} // namespace NanoScanStudio
