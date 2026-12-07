// mainwindow.h - the Thermal Viewer window.
//
// Layout: the picture on the left (ImageView), a scrolling side panel on the right with three groups
// (Readings, Display, Camera), a status bar at the bottom, and File / Options / About menus.
//
// How it runs
// -----------
// A 15 ms timer calls tick(). Each tick takes the newest frame (from the camera, or from a saved capture
// being played back), smooths the temperature codes over time, renders the picture (render.h), updates
// the readings, and calls refreshUi().
//
// Every control registers a small "refresher" function when it is built. refreshUi() runs them all, so a
// control always shows the current value whichever way it was changed (side panel, menu, keyboard, the
// Display/Camera Settings windows, or the camera itself reporting back). Each refresher blocks the
// control's signals while it updates it, so refreshing never triggers a change.
//
// Display options live in thermal::View and only affect drawing. Camera options go through
// thermal::Controls, which sends them to the camera on its own thread (camera.h).
#pragma once
#include <QMainWindow>
#include <QTimer>
#include <functional>
#include <memory>
#include <opencv2/core.hpp>
#include <vector>

#include "camera.h"
#include "render.h"

class ImageView;
class HelpWindow;
namespace thermal { class Upscaler; }
class QLabel;
class QDialog;
class QFormLayout;
class QGroupBox;
class QSlider;

class MainWindow : public QMainWindow {
  Q_OBJECT
 public:
  explicit MainWindow(QWidget *parent = nullptr);
  ~MainWindow() override;
  void connectCamera();                         // opens the camera (offers to restart as administrator)
  bool loadCapture(const QString &path);        // plays a saved capture instead of the camera
  void enableTisr() { setTisr(true); }          // for the --tisr command-line option
  void openHelp(const QString &page) { showHelp(page); }   // for the --help-page option
  static bool writeImage(const QImage &img, const QString &path);   // PNG/JPEG via OpenCV

 private:
  // ---- building the interface (each also registers refreshers)
  void buildMenus();
  QWidget *buildSidePanel();
  QGroupBox *buildDisplayGroup();
  QGroupBox *buildCameraGroup();
  QGroupBox *buildReadoutGroup();
  // A labelled slider with its value shown on the right. text formats a value for display; get/set read
  // and write the setting; enabled (optional) greys it out when it does not apply; camera = true also
  // greys it out until the camera's settings are known. tip is the tooltip.
  QSlider *addSlider(QFormLayout *form, const QString &title, const QString &tip, int min, int max, int step,
                     std::function<QString(int)> text, std::function<int()> get, std::function<void(int)> set,
                     std::function<bool()> enabled = nullptr, bool camera = false);
  // Shows a group in its own window (Options > Display Settings / Camera Settings).
  void showDialog(QDialog *&dlg, const QString &title, QGroupBox *(MainWindow::*build)());
  void refreshUi();

  // ---- actions
  void tick();
  void openCapture();
  void saveSnapshot();
  void saveCsv();
  void showHelp(const QString &page = "index.html");
  void aboutApp();
  void cameraInfo();
  void cameraChange(std::function<void(thermal::Settings &)> fn);
  void cameraShutter();
  void setTisr(bool on);
  void restartAsAdmin();
  QString saveLocation(const QString &name) const;   // the real user's Desktop, even when running as root
  void giveFileToUser(const QString &path) const;     // makes a saved file belong to the real user

  // ---- state
  thermal::Camera camera_;
  std::unique_ptr<thermal::Upscaler> upscaler_;
  thermal::View view_;
  thermal::Stats stats_;
  std::vector<uint8_t> frame_;   // the frame being shown
  uint64_t seen_ = 0;            // number of the last camera frame taken
  cv::Mat ema_;                  // temperature codes smoothed over time (CV_32F, 96 x 96)
  cv::Mat temps_;                // the same in degC, for readings and CSV export
  bool have_frame_ = false;

  std::vector<std::vector<uint8_t>> file_frames_;   // playback of a saved capture (empty = live camera)
  size_t file_index_ = 0;
  QString source_ = "no camera";

  // ---- widgets
  ImageView *image_ = nullptr;
  QWidget *side_ = nullptr;
  QLabel *cursor_ = nullptr, *hottest_ = nullptr, *coldest_ = nullptr, *centre_ = nullptr, *rate_ = nullptr,
         *camstate_ = nullptr, *tisrstate_ = nullptr;
  QDialog *display_dlg_ = nullptr, *camera_dlg_ = nullptr;
  HelpWindow *help_ = nullptr;
  std::vector<std::function<void()>> refreshers_;   // keep every control in step with the current values
  QTimer timer_;
  cv::Point cursor_cell_;        // grid cell under the mouse
  bool cursor_valid_ = false;
  int frames_counted_ = 0;       // frame-rate measurement
  qint64 rate_since_ = 0;
  double fps_ = 0;
};
