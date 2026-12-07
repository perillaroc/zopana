#pragma once

class QString;
class QWidget;

namespace AboutDialog {
enum class Page { Overview, ThirdPartyLicenses };
void show(QWidget *parent, const QString &mpvVersion, Page initialPage);
}
