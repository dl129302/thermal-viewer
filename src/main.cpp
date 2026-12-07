// main.cpp - Thermal Viewer: live picture, readings and settings for the Topdon TC001 Mini thermal camera.
//
// Source files
//   main.cpp        start-up and command-line options (this file)
//   mainwindow.*    the window: side panel, menus, the 15 ms update loop
//   imageview.*     the picture widget (scaling, mouse position)
//   render.*        turning a frame into the picture: palettes, colour bar, markers
//   camera.*        opening the camera (libuvc), receiving frames, the camera-settings worker
//   upscaler.*      TISR: AI super-resolution with Real-ESRGAN on a worker thread
//   helpwindow.*    the built-in help viewer (pages in docs/help)
//   ../hik_proto.h  the camera's settings protocol (see docs/PROTOCOL.md)
//
// The camera can only be opened as root on macOS (the system camera driver holds it). From the
// installed app, the window offers "Restart as Administrator"; from a terminal, run it with sudo
// (sh run.sh).
//
// Command line (mainly for testing):
//   "Thermal Viewer"                          live camera
//   "Thermal Viewer" --open CAPTURE.bin       play a saved capture instead (no administrator rights needed)
//   ... --tisr                                start with TISR on
//   ... --help-page PAGE                      open a help page (with --screenshot: picture of the help window)
//   ... --screenshot OUT.png                  save a picture of the window after a moment, then quit
#include <QApplication>
#include <QTimer>

#include "mainwindow.h"

int main(int argc, char **argv) {
  QApplication app(argc, argv);
  QApplication::setApplicationName("Thermal Viewer");
  QApplication::setApplicationVersion("1.0");
  QString open, shot, helpPage;
  bool tisr = false;
  QStringList args = app.arguments();
  for (int i = 1; i + 1 < args.size(); i++) {
    if (args[i] == "--open") open = args[i + 1];
    if (args[i] == "--screenshot") shot = args[i + 1];
    if (args[i] == "--help-page") helpPage = args[i + 1];
  }
  tisr = args.contains("--tisr");
  MainWindow w;
  w.show();
  if (open.isEmpty()) QTimer::singleShot(0, &w, &MainWindow::connectCamera);
  else w.loadCapture(open);
  if (tisr) w.enableTisr();
  if (!helpPage.isEmpty()) w.openHelp(helpPage);
  if (!shot.isEmpty())   // give the window (and TISR, which loads its model first) time to show a picture
    QTimer::singleShot(tisr ? 4000 : 1500, &w, [&] {
      QWidget *target = &w;
      if (!helpPage.isEmpty())
        for (QWidget *t : QApplication::topLevelWidgets())
          if (t->isVisible() && t != &w && t->windowTitle().contains("Help")) target = t;
      QImage g = target->grab().toImage();
      fprintf(stderr, "screenshot %dx%d saved=%d\n", g.width(), g.height(), (int)MainWindow::writeImage(g, shot));
      app.quit();
    });
  return app.exec();
}
