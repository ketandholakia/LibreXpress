#include "AboutDialog.h"

#include "AboutInfo.h"

#include <QDialogButtonBox>
#include <QFont>
#include <QImage>
#include <QLabel>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QTabWidget>
#include <QTextBrowser>
#include <QVBoxLayout>
#include <QtGlobal>

namespace librexpress {

AboutDialog::AboutDialog(const QString& mupdfVersion, QWidget* parent) : QDialog(parent) {
    setWindowTitle(tr("About LibreXpress"));
    auto* layout = new QVBoxLayout(this);

    // The logo has a transparent background and dark lettering, so keep a white card behind it.
    auto* logo = new QLabel;
    const QImage image(QStringLiteral(":/librexpress/LibreXpress_logo.png"));
    if (!image.isNull()) {
        const qreal dpr = devicePixelRatioF();
        QPixmap pixmap = QPixmap::fromImage(image.scaledToWidth(int(380 * dpr), Qt::SmoothTransformation));
        pixmap.setDevicePixelRatio(dpr);
        logo->setPixmap(pixmap);
    }
    logo->setAlignment(Qt::AlignCenter);
    logo->setObjectName(QStringLiteral("aboutLogoCard"));
    layout->addWidget(logo);

    auto* tabs = new QTabWidget;
    layout->addWidget(tabs, 1);

    // --- About -----------------------------------------------------------------------------
    auto* about = new QTextBrowser;
    about->setOpenExternalLinks(true);
    QString runtime = tr("Qt %1 (built with Qt %2)").arg(QString::fromLatin1(qVersion()),
                                                         QStringLiteral(QT_VERSION_STR));
    if (!mupdfVersion.isEmpty()) runtime += tr("; MuPDF %1").arg(mupdfVersion.toHtmlEscaped());
    about->setHtml(
        tr("<h3>LibreXpress %4</h3>"
           "<p>Open-source prepress preflight and fix-up tool for label, flexo, offset and packaging "
           "PDFs: separations, ink values, preflight profiles and reports, page boxes, and fix-ups.</p>"
           "<p>%1</p>"
           "<p>This program is free software: you can redistribute it and/or modify it under the terms "
           "of the GNU Affero General Public License, version 3 or (at your option) any later version. "
           "It is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY. See the "
           "License tab for the full text.</p>"
           "<p>Source code: <a href=\"%2\">%2</a></p>"
           "<p>%3</p>")
            .arg(copyrightLine().toHtmlEscaped(), projectUrl().toHtmlEscaped(), runtime.toHtmlEscaped(),
                 QStringLiteral(LIBREXPRESS_VERSION)));
    tabs->addTab(about, tr("About"));

    // --- Third-party credits ------------------------------------------------------------------
    auto* credits = new QTextBrowser;
    credits->setOpenExternalLinks(true);
    credits->setHtml(creditsHtml(thirdPartyCredits()));
    tabs->addTab(credits, tr("Third-party credits"));

    // --- License -------------------------------------------------------------------------------
    auto* license = new QPlainTextEdit;
    license->setReadOnly(true);
    QFont mono(QStringLiteral("Consolas"));
    mono.setStyleHint(QFont::Monospace);
    license->setFont(mono);
    const QString text = licenseText();
    license->setPlainText(text.isEmpty() ? tr("The license text could not be loaded. See the LICENSE file "
                                              "in the source repository.")
                                         : text);
    tabs->addTab(license, tr("License"));

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::accept);
    layout->addWidget(buttons);

    resize(720, 640);
}

}  // namespace librexpress
