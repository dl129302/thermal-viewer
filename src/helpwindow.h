// helpwindow.h - the built-in help viewer (File > Thermal Viewer Help).
//
// Shows the HTML pages in the app's help folder with a simple browser (Back, Forward, Contents).
// The pages are plain HTML without images, so no web engine is needed. In the installed app they are in
// Thermal Viewer.app/Contents/Resources/help; when run from a source build, in docs/help.
// Links to web sites open in the user's default browser.
#pragma once
#include <QDialog>
#include <QUrl>

class QTextBrowser;

class HelpWindow : public QDialog {
  Q_OBJECT
 public:
  explicit HelpWindow(QWidget *parent = nullptr);
  void showPage(const QString &page);   // e.g. "index.html" or "licenses.html"
  static QString helpFolder();          // where the help pages are, or empty if not found

 private:
  void openLink(const QUrl &url);
  QTextBrowser *browser_;
};
