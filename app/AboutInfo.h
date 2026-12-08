#pragma once

#include <QList>
#include <QString>

namespace librexpress {

/** One third-party component LibreXpress builds on. */
struct Credit {
    QString name;
    QString role;     // what LibreXpress uses it for
    QString license;  // short license name
    QString url;      // project home page
    bool bundledInMuPdf = false;
};

/** Components shown in the About dialog's credits tab (also listed in THIRD_PARTY_NOTICES.md). */
QList<Credit> thirdPartyCredits();

/** The credits as HTML for a QTextBrowser: a table with links, all text HTML-escaped. */
QString creditsHtml(const QList<Credit>& credits);

/** Full text of the LICENSE file (AGPL-3.0) embedded in the executable; empty if missing. */
QString licenseText();

/** Project facts shown on the About tab. */
QString copyrightLine();
QString projectUrl();

}  // namespace librexpress
