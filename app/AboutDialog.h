#pragma once

#include <QDialog>

namespace librexpress {

/**
 * Help > About LibreXpress: logo, version, copyright and license, a credits tab for the third-party
 * components (MuPDF, Qt and the libraries bundled in MuPDF) and the full AGPL license text.
 * `mupdfVersion` may be empty when it is not known.
 */
class AboutDialog : public QDialog {
public:
    explicit AboutDialog(const QString& mupdfVersion, QWidget* parent = nullptr);
};

}  // namespace librexpress
