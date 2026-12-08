// Tests for the About dialog's data: the credits list, the HTML it produces, and the embedded
// LICENSE text. Needs no display.
#include <QString>

#include <cstdio>

#include "../AboutInfo.h"

static int g_failures = 0;
#define CHECK(cond)                                                                  \
    do {                                                                             \
        if (!(cond)) {                                                               \
            std::printf("FAIL line %d: %s\n", __LINE__, #cond);                      \
            ++g_failures;                                                            \
        }                                                                            \
    } while (0)

int main() {
    using namespace librexpress;
    const QList<Credit> credits = thirdPartyCredits();

    auto find = [&](const char* prefix) -> const Credit* {
        for (const Credit& c : credits)
            if (c.name.startsWith(QLatin1String(prefix))) return &c;
        return nullptr;
    };

    // The two components that decide LibreXpress's own license must be credited.
    const Credit* mupdf = find("MuPDF");
    const Credit* qt = find("Qt");
    const Credit* lucide = find("Lucide");
    CHECK(mupdf && mupdf->license.contains("AGPL") && !mupdf->bundledInMuPdf);
    CHECK(qt && qt->license.contains("LGPL"));
    CHECK(lucide && lucide->license.contains("ISC") && !lucide->bundledInMuPdf);
    CHECK(find("zxing-cpp") && find("zxing-cpp")->bundledInMuPdf);
    CHECK(find("HarfBuzz") && find("FreeType") && find("Little CMS") && find("Tesseract") &&
          find("Leptonica") && find("zint"));

    for (const Credit& c : credits) {
        CHECK(!c.name.isEmpty() && !c.role.isEmpty() && !c.license.isEmpty());
        CHECK(c.url.startsWith("https://") || c.url.startsWith("http://"));
    }

    // HTML: every name appears, links are present, and markup in the data is escaped.
    const QString html = creditsHtml(credits);
    for (const Credit& c : credits) CHECK(html.contains(c.name.toHtmlEscaped()));
    CHECK(html.contains("href=\"https://mupdf.com\""));
    CHECK(html.contains("(bundled)"));
    const QString escaped = creditsHtml({{"A & <B>", "uses \"quotes\"", "X<Y", "https://x.test/?a=1&b=2", false}});
    CHECK(escaped.contains("A &amp; &lt;B&gt;"));
    CHECK(escaped.contains("X&lt;Y"));
    CHECK(escaped.contains("a=1&amp;b=2"));
    CHECK(!escaped.contains("<B>"));

    // The AGPL text is embedded and is the real license, not a stub.
    const QString license = licenseText();
    CHECK(license.contains("GNU AFFERO GENERAL PUBLIC LICENSE"));
    CHECK(license.contains("Version 3, 19 November 2007"));
    CHECK(license.size() > 30000);

    CHECK(copyrightLine().contains("Ketan Dholakia"));
    CHECK(projectUrl().startsWith("https://github.com/"));

    if (g_failures == 0) std::puts("about_info_test: all passed");
    return g_failures == 0 ? 0 : 1;
}
