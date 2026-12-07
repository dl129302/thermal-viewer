// helpwindow.cpp - see helpwindow.h.
#include "helpwindow.h"

#include <pwd.h>
#include <unistd.h>

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QProcess>
#include <QPushButton>
#include <QTextBrowser>
#include <QVBoxLayout>

QString HelpWindow::helpFolder() {
  const QString app = QCoreApplication::applicationDirPath();
  for (const QString &c : {app + "/../Resources/help",          // inside Thermal Viewer.app
                           app + "/../../../../docs/help",      // build/Thermal Viewer.app/Contents/MacOS -> source
                           app + "/../docs/help"}) {            // a plain build next to the source
    if (QFileInfo::exists(c + "/index.html")) return QDir::cleanPath(c);
  }
  return {};
}

HelpWindow::HelpWindow(QWidget *parent) : QDialog(parent) {
  setWindowTitle("Thermal Viewer Help");
  resize(760, 820);

  browser_ = new QTextBrowser;
  browser_->setOpenLinks(false);   // we decide: pages here, web links in the browser
  connect(browser_, &QTextBrowser::anchorClicked, this, &HelpWindow::openLink);

  auto *back = new QPushButton("Back");
  auto *forward = new QPushButton("Forward");
  auto *home = new QPushButton("Contents");
  back->setToolTip("Go back to the previous help page");
  forward->setToolTip("Go forward again");
  home->setToolTip("Show the list of help topics");
  back->setEnabled(false);
  forward->setEnabled(false);
  connect(back, &QPushButton::clicked, browser_, &QTextBrowser::backward);
  connect(forward, &QPushButton::clicked, browser_, &QTextBrowser::forward);
  connect(home, &QPushButton::clicked, this, [this] { showPage("index.html"); });
  connect(browser_, &QTextBrowser::backwardAvailable, back, &QWidget::setEnabled);
  connect(browser_, &QTextBrowser::forwardAvailable, forward, &QWidget::setEnabled);

  auto *bar = new QHBoxLayout;
  bar->addWidget(back);
  bar->addWidget(forward);
  bar->addWidget(home);
  bar->addStretch(1);
  auto *v = new QVBoxLayout(this);
  v->addLayout(bar);
  v->addWidget(browser_);

  if (helpFolder().isEmpty()) browser_->setHtml("<h2>Help not found</h2><p>The help pages are missing from this copy of Thermal Viewer.</p>");
}

void HelpWindow::showPage(const QString &page) {
  QString folder = helpFolder();
  if (folder.isEmpty()) return;
  // Absolute file URLs, so relative links between pages (and to ../licenses) resolve like in a browser.
  browser_->setSource(QUrl::fromLocalFile(folder + "/" + page));
}

void HelpWindow::openLink(const QUrl &url) {
  if (url.scheme() == "http" || url.scheme() == "https" || url.scheme() == "mailto") {
    // When Thermal Viewer runs as administrator, open the browser as the real user, not as root.
    const char *user = getenv("SUDO_USER");
    if (geteuid() == 0 && user && *user)
      QProcess::startDetached("/usr/bin/sudo", {"-u", user, "/usr/bin/open", url.toString()});
    else
      QDesktopServices::openUrl(url);
    return;
  }
  browser_->setSource(url);   // another help page, or an anchor in this one
}
