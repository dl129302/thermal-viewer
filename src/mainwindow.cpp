// mainwindow.cpp - the Thermal Viewer window. See mainwindow.h for how the pieces fit together.
#include "mainwindow.h"

#include <grp.h>
#include <pwd.h>
#include <unistd.h>

#include <QAbstractItemView>
#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QSplitter>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSlider>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTextStream>
#include <QVBoxLayout>
#include <algorithm>
#include <iterator>
#include <memory>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "helpwindow.h"
#include "imageview.h"
#include "upscaler.h"

using thermal::Settings;


// Temperature range names, in the order of thermal::Settings::range.
static const char *kRangeNames[] = {"Automatic", "Normal (low temperatures)", "High temperatures"};

// Typical emissivities for the Material list (approximate values from standard tables).
struct Material { const char *name; int emissivity; };
static const Material kMaterials[] = {
    {"Default: circuit board", 95}, {"Human skin", 98}, {"Water", 96}, {"Matte black paint", 97}, {"Wood", 94},
    {"Paper", 93}, {"Concrete", 92}, {"Plastic", 91}, {"Brick", 90}, {"Rubber", 95}, {"Glass", 92},
    {"Painted metal", 90}, {"Oxidised steel", 79},
};

// ------------------------------------------------------------------------------------------------ construction
MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent) {
  setWindowTitle("Thermal Viewer");
  {   // the super-resolution model ships in thermal-viewer/models (the program is in thermal-viewer/build)
    QString dir = QCoreApplication::applicationDirPath(), model;
    for (const QString &c : {dir + "/../models", dir + "/models", dir + "/../Resources/models"}) {
      QString f = QDir(c).absoluteFilePath("realesr-general-x4v3.onnx");
      if (QFileInfo::exists(f)) { model = QDir::cleanPath(f); break; }
    }
    upscaler_ = std::make_unique<thermal::Upscaler>(model.isEmpty() ? std::string("models/realesr-general-x4v3.onnx")
                                                                    : model.toStdString());
  }
  image_ = new ImageView;
  image_->setPlaceholder("Connecting to the camera...");
  image_->setToolTip("Move the mouse to read a temperature; click to pin a point (C clears pins)");

  // Mouse: x beyond kPicture is the colour bar, which has no readings.

  connect(image_, &ImageView::hovered, this, [this](double x, double y) {
    cursor_valid_ = x < thermal::kPicture && thermal::picture_to_grid(view_, x, y, cursor_cell_);
  });
  connect(image_, &ImageView::left, this, [this] { cursor_valid_ = false; });
  connect(image_, &ImageView::clicked, this, [this](double x, double y) {
    cv::Point c;
    if (x < thermal::kPicture && thermal::picture_to_grid(view_, x, y, c)) view_.pins.push_back(c);
  });

  // Picture on the left, options down the right (a plain splitter: drag the divider to resize).
  side_ = buildSidePanel();
  auto *split = new QSplitter(Qt::Horizontal);
  split->addWidget(image_);
  split->addWidget(side_);
  split->setStretchFactor(0, 1);
  split->setStretchFactor(1, 0);
  split->setCollapsible(0, false);
  split->setSizes({800, 380});
  setCentralWidget(split);

  buildMenus();
  statusBar()->showMessage("Starting...");
  resize(1180, 820);

  connect(&timer_, &QTimer::timeout, this, &MainWindow::tick);
  timer_.start(15);
}

MainWindow::~MainWindow() {
  timer_.stop();
  camera_.close();
}

// ------------------------------------------------------------------------------------------------ interface
QSlider *MainWindow::addSlider(QFormLayout *form, const QString &title, const QString &tip, int min, int max, int step,
                               std::function<QString(int)> text, std::function<int()> get, std::function<void(int)> set,
                               std::function<bool()> enabled, bool camera) {
  auto *row = new QWidget;
  auto *h = new QHBoxLayout(row);
  h->setContentsMargins(0, 0, 0, 0);
  auto *s = new QSlider(Qt::Horizontal);
  s->setRange(min, max);
  s->setSingleStep(step);
  s->setPageStep(step * 5);
  auto *value = new QLabel;
  value->setMinimumWidth(64);
  value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  h->addWidget(s, 1);
  h->addWidget(value);
  auto *name = new QLabel(title);
  for (QWidget *w : {(QWidget *)s, (QWidget *)value, (QWidget *)name}) w->setToolTip(tip);
  form->addRow(name, row);
  // Snap to the step so dragging gives round values, and apply at once (camera changes are coalesced
  // by thermal::Controls, so dragging does not flood the camera).
  connect(s, &QSlider::valueChanged, this, [=](int v) {
    int snapped = min + (int)std::lround((v - min) / double(step)) * step;
    value->setText(text(snapped));
    set(snapped);
  });
  refreshers_.push_back([=] {
    bool on = enabled ? enabled() : true;
    if (camera) on = on && camera_.controls() && camera_.controls()->ready();
    s->setEnabled(on);
    name->setEnabled(on);
    if (!s->isSliderDown()) {
      QSignalBlocker b(s);
      s->setValue(get());
    }
    value->setText(text(s->value()));
  });
  return s;
}

QGroupBox *MainWindow::buildDisplayGroup() {
  auto *box = new QGroupBox("Display");
  auto *form = new QFormLayout(box);

  auto *viewSel = new QComboBox;
  viewSel->addItems({"Camera image (like the app)", "Temperature map"});
  viewSel->setToolTip("Camera image: the camera's own sharp picture, coloured like the TopInfrared app (key V).\n"
                      "Temperature map: the 96 x 96 temperature readings coloured on a true temperature scale.");
  form->addRow("Picture", viewSel);
  connect(viewSel, &QComboBox::activated, this, [this](int i) { view_.camera_image = i == 0; });
  refreshers_.push_back([=] { QSignalBlocker b(viewSel); viewSel->setCurrentIndex(view_.camera_image ? 0 : 1); });

  auto *pal = new QComboBox;
  for (auto &p : thermal::kPalettes) pal->addItem(p.name);
  pal->setToolTip("Colour scheme for the picture and the colour bar (key P for the next one)");
  form->addRow("Palette", pal);
  connect(pal, &QComboBox::activated, this, [this](int i) { view_.palette = i; });
  refreshers_.push_back([=] { QSignalBlocker b(pal); pal->setCurrentIndex(view_.palette); });

  auto *tisr = new QComboBox;
  tisr->addItems({"Off", "High (AI x4)"});
  tisr->setToolTip("Thermal Image Super-Resolution, like the TopInfrared app's TISR High (key U).\n"
                   "An AI model (Real-ESRGAN) enlarges the camera picture 4x with crisper edges and less speckle.\n"
                   "It changes the look only, not the temperatures, and updates the picture about 5 times a second.\n"
                   "Camera image view only.");
  form->addRow("TISR", tisr);
  connect(tisr, &QComboBox::activated, this, [this](int i) { setTisr(i == 1); });
  refreshers_.push_back([=] {
    QSignalBlocker b(tisr);
    tisr->setCurrentIndex(view_.tisr ? 1 : 0);
    tisr->setEnabled(view_.camera_image);
  });

  auto check = [&](const QString &title, const QString &tip, bool thermal::View::*field,
                   std::function<bool()> enabled = nullptr) {
    auto *c = new QCheckBox(title);
    c->setToolTip(tip);
    form->addRow("", c);
    connect(c, &QCheckBox::toggled, this, [this, field](bool on) { view_.*field = on; });
    refreshers_.push_back([=] {
      QSignalBlocker b(c);
      c->setChecked(view_.*field);
      if (enabled) c->setEnabled(enabled());
    });
  };
  auto tempMap = [this] { return !view_.camera_image; };
  check("Automatic colour range",
        "Temperature map: spread the colours over this scene's temperatures (key A).\n"
        "Turn off to use the fixed range below, so colours keep the same meaning from scene to scene.",
        &thermal::View::auto_range, tempMap);
  auto manual = [this] { return !view_.camera_image && !view_.auto_range; };
  auto degrees = [](int v) { return QString("%1 °C").arg(v); };
  addSlider(form, "Range from", "Temperature map: the temperature shown as the coldest colour", -20, 150, 1, degrees, [this] { return (int)std::lround(view_.manual_lo); },
            [this](int v) { view_.manual_lo = v; view_.manual_hi = std::max(view_.manual_hi, v + 1.0); }, manual);
  addSlider(form, "Range to", "Temperature map: the temperature shown as the hottest colour", -19, 200, 1, degrees, [this] { return (int)std::lround(view_.manual_hi); },
            [this](int v) { view_.manual_hi = v; view_.manual_lo = std::min(view_.manual_lo, v - 1.0); }, manual);
  addSlider(form, "Smoothing",
            "Averages readings over time to calm sensor noise.\n"
            "Pixels that change quickly (moving objects) follow at once whatever the setting.\n"
            "0 % = raw readings, 90 % = very steady.", 0, 90, 5, [](int v) { return QString("%1 %").arg(v); },
            [this] { return (int)std::lround(view_.smoothing * 100); }, [this](int v) { view_.smoothing = v / 100.0; });
  addSlider(form, "Reading trim",
            "Adds a fixed correction to every reading, for example to match a reference thermometer\n"
            "(keys [ and ] change it by 0.5 °C). Display only: nothing is sent to the camera.", -100, 100, 1, [](int v) { return QString("%1%2 °C").arg(v > 0 ? "+" : "").arg(v / 10.0, 0, 'f', 1); },
            [this] { return (int)std::lround(view_.trim * 10); }, [this](int v) { view_.trim = v / 10.0; });
  check("Sharpen", "Makes edges in the picture crisper (key S). Display only.", &thermal::View::sharpen);
  check("Outlines", "Temperature map: faint white lines where the temperature changes sharply (key E)",
        &thermal::View::outlines, tempMap);
  check("Hottest / coldest markers", "Crosses with readings on the hottest and coldest points (key H)",
        &thermal::View::markers);
  check("Wide frame", "Shrinks the picture a little so its edges are easy to see (key G)", &thermal::View::wide);

  auto *clear = new QPushButton("Clear pinned points");
  clear->setToolTip("Removes all points you pinned by clicking the picture (key C)");
  form->addRow("", clear);
  connect(clear, &QPushButton::clicked, this, [this] { view_.pins.clear(); });
  return box;
}

QGroupBox *MainWindow::buildCameraGroup() {
  auto *box = new QGroupBox("Camera");
  auto *form = new QFormLayout(box);
  auto shown = [this] { return camera_.controls() ? camera_.controls()->shown() : Settings(); };
  auto ready = [this] { return camera_.controls() && camera_.controls()->ready(); };

  addSlider(form, "Emissivity",
            "How well the surface gives off heat, from 0.01 to 1.00. Most non-shiny surfaces are 0.90-0.98;\n"
            "shiny metal is much lower and reads too cold unless this is set. Sent to the camera (keys , and .).",
            1, 100, 1, [](int v) { return QString::number(v / 100.0, 'f', 2); },
            [=] { return shown().emissivity; }, [this](int v) { cameraChange([v](Settings &s) { s.emissivity = v; }); }, nullptr, true);

  // Material list. Item 0, "Default", is the circuit-board value 0.95 (also the camera's factory setting).
  // The list shows the material matching the current emissivity: the one last picked if its value still
  // matches (several materials share a value), otherwise the first match, otherwise nothing selected.
  auto *mat = new QComboBox;
  for (auto &m : kMaterials) mat->addItem(m.emissivity ? QString("%1 (%2)").arg(m.name).arg(m.emissivity / 100.0, 0, 'f', 2) : m.name);
  mat->setToolTip("Sets the emissivity to a typical value for the chosen material.\n"
                  "Default sets 0.95, right for circuit boards and the camera's factory setting.");
  mat->setPlaceholderText("Choose a material...");   // shown when the emissivity matches no material
  form->addRow("Material", mat);
  auto picked = std::make_shared<int>(0);
  connect(mat, &QComboBox::activated, this, [this, picked](int i) {
    int e = kMaterials[i].emissivity;
    *picked = i;
    cameraChange([e](Settings &s) { s.emissivity = e; });
  });
  refreshers_.push_back([=] {
    mat->setEnabled(ready());
    if (mat->view()->isVisible()) return;   // leave the list alone while it is open
    int e = shown().emissivity, idx = -1;
    if (kMaterials[*picked].emissivity == e) idx = *picked;
    else
      for (int i = 0; i < (int)std::size(kMaterials); i++)
        if (kMaterials[i].emissivity == e) { idx = i; break; }
    QSignalBlocker b(mat);
    mat->setCurrentIndex(ready() ? idx : -1);
  });

  addSlider(form, "Distance",
            "Distance from the camera to the object. The camera corrects for the air in between;\n"
            "it matters most beyond a few metres. Sent to the camera (keys - and =).", 30, 2000, 10,
            [](int v) { return v < 100 ? QString("%1 cm").arg(v) : QString("%1 m").arg(v / 100.0, 0, 'f', 1); },
            [=] { return shown().distance; }, [this](int v) { cameraChange([v](Settings &s) { s.distance = v; }); }, nullptr, true);
  addSlider(form, "Room temperature",
            "Temperature of the surroundings. Surfaces reflect some of the heat around them, and the\n"
            "camera uses this to subtract it. Sent to the camera (keys 9 and 0).", -200, 600, 5, [](int v) { return QString("%1 °C").arg(v / 10.0, 0, 'f', 1); },
            [=] { return (int)std::lround(shown().env * 10); },
            [this](int v) { cameraChange([v](Settings &s) { s.env = v / 10.0; }); }, nullptr, true);

  auto *range = new QComboBox;
  for (auto *n : kRangeNames) range->addItem(n);
  range->setToolTip("Measuring range of the camera (key R cycles).\n"
                    "Normal: everyday temperatures, finest detail. High: hot objects such as stoves and engines.\n"
                    "Automatic: the camera switches by itself.");
  form->addRow("Range", range);
  connect(range, &QComboBox::activated, this, [this](int i) { cameraChange([i](Settings &s) { s.range = i; }); });
  refreshers_.push_back([=] {
    QSignalBlocker b(range);
    range->setEnabled(ready());
    range->setCurrentIndex(std::clamp(shown().range, 0, 2));
  });

  addSlider(form, "Contrast",
            "Contrast of the camera's own picture (keys K and L). Does not change temperatures.", 0, 100, 1, [](int v) { return QString::number(v); }, [=] { return shown().contrast; },
            [this](int v) { cameraChange([v](Settings &s) { s.contrast = v; }); }, nullptr, true);
  addSlider(form, "Detail",
            "How strongly the camera brings out fine detail in its picture (keys N and M).\n"
            "Does not change temperatures.", 0, 100, 1, [](int v) { return QString::number(v); }, [=] { return shown().detail; },
            [this](int v) { cameraChange([v](Settings &s) { s.detail = v; }); }, nullptr, true);

  auto *shutter = new QPushButton("Shutter (recalibrate)");
  shutter->setToolTip("The camera closes its shutter for a moment and evens out the picture (key T).\n"
                      "Use it if the picture looks patchy or after a big temperature change.");
  form->addRow("", shutter);
  connect(shutter, &QPushButton::clicked, this, &MainWindow::cameraShutter);
  refreshers_.push_back([=] { shutter->setEnabled(ready()); });

  auto *note = new QLabel("Contrast and detail change the camera image only, not the temperatures.");
  note->setWordWrap(true);
  note->setStyleSheet("color: gray; font-size: 11px;");
  form->addRow(note);
  return box;
}

QGroupBox *MainWindow::buildReadoutGroup() {
  auto *box = new QGroupBox("Readings");
  auto *form = new QFormLayout(box);
  cursor_ = new QLabel("-"); hottest_ = new QLabel("-"); coldest_ = new QLabel("-");
  centre_ = new QLabel("-"); rate_ = new QLabel("-"); camstate_ = new QLabel("-");
  camstate_->setWordWrap(true);
  tisrstate_ = new QLabel("off");
  tisrstate_->setWordWrap(true);
  auto row = [&](const QString &name, QLabel *value, const QString &tip) {
    auto *l = new QLabel(name);
    l->setToolTip(tip);
    value->setToolTip(tip);
    form->addRow(l, value);
  };
  row("Cursor", cursor_, "Temperature under the mouse pointer");
  row("Hottest", hottest_, "Hottest reading in the picture (marked with a cross)");
  row("Coldest", coldest_, "Coldest reading in the picture (marked with a cross)");
  row("Centre", centre_, "Reading at the centre of the picture");
  row("Frame rate", rate_, "Pictures drawn per second (the camera sends 25)");
  row("TISR", tisrstate_, "State of the AI super-resolution and how many pictures a second it manages");
  row("Camera", camstate_, "Connection and the result of the last camera setting sent");
  return box;
}

QWidget *MainWindow::buildSidePanel() {
  auto *panel = new QWidget;
  auto *v = new QVBoxLayout(panel);
  v->addWidget(buildReadoutGroup());
  v->addWidget(buildDisplayGroup());
  v->addWidget(buildCameraGroup());
  v->addStretch(1);
  auto *scroll = new QScrollArea;
  scroll->setWidget(panel);
  scroll->setWidgetResizable(true);
  scroll->setMinimumWidth(360);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  return scroll;
}

void MainWindow::showDialog(QDialog *&dlg, const QString &title, QGroupBox *(MainWindow::*build)()) {
  if (!dlg) {
    dlg = new QDialog(this);
    dlg->setWindowTitle(title);
    auto *v = new QVBoxLayout(dlg);
    v->addWidget((this->*build)());
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(buttons, &QDialogButtonBox::rejected, dlg, &QDialog::hide);
    v->addWidget(buttons);
    dlg->setMinimumWidth(420);
  }
  refreshUi();
  dlg->show();
  dlg->raise();
  dlg->activateWindow();
}

void MainWindow::buildMenus() {
  auto noRole = [](QAction *a) { a->setMenuRole(QAction::NoRole); return a; };   // keep macOS from moving items

  QMenu *file = menuBar()->addMenu("&File");
  file->setToolTipsVisible(true);
  auto tip = [](QAction *a, const QString &t) { a->setToolTip(t); a->setStatusTip(t); return a; };
  tip(noRole(file->addAction("Open Capture...", QKeySequence::Open, this, &MainWindow::openCapture)),
      "Play a saved recording from the camera instead of the live picture");
  tip(noRole(file->addAction("Connect Camera", this, [this] { file_frames_.clear(); connectCamera(); })),
      "Connect to the camera again (after unplugging it, or to stop playing a recording)");
  QAction *admin = tip(noRole(file->addAction("Restart as Administrator...", this, &MainWindow::restartAsAdmin)),
                       "macOS needs administrator permission before the app can use the camera");
  admin->setVisible(geteuid() != 0);
  file->addSeparator();
  tip(noRole(file->addAction("Save Snapshot...", QKeySequence::Save, this, &MainWindow::saveSnapshot)),
      "Save the picture as shown, with markers and colour bar, as PNG or JPEG");
  tip(noRole(file->addAction("Save Temperatures as CSV...", QKeySequence("Ctrl+Shift+S"), this, &MainWindow::saveCsv)),
      "Save all 96 x 96 readings in °C as a spreadsheet file");
  file->addSeparator();
  tip(noRole(file->addAction("Thermal Viewer Help", QKeySequence::HelpContents, this, [this] { showHelp(); })),
      "How to use Thermal Viewer");
  file->addSeparator();
  QAction *quit = file->addAction("Quit", QKeySequence::Quit, qApp, &QApplication::quit);
  quit->setMenuRole(QAction::QuitRole);

  QMenu *opt = menuBar()->addMenu("&Options");
  QMenu *pic = opt->addMenu("Picture");
  auto *picGroup = new QActionGroup(this);
  QAction *camImg = noRole(pic->addAction("Camera Image (like the app)"));
  QAction *tmap = noRole(pic->addAction("Temperature Map"));
  for (QAction *a : {camImg, tmap}) { a->setCheckable(true); picGroup->addAction(a); }
  camImg->setShortcut(QKeySequence("V"));
  connect(camImg, &QAction::triggered, this, [this] { view_.camera_image = !view_.camera_image; });   // V toggles
  connect(tmap, &QAction::triggered, this, [this] { view_.camera_image = false; });
  refreshers_.push_back([=] { camImg->setChecked(view_.camera_image); tmap->setChecked(!view_.camera_image); });

  QMenu *palMenu = opt->addMenu("Palette");
  auto *palGroup = new QActionGroup(this);
  std::vector<QAction *> palActs;
  for (int i = 0; i < (int)thermal::kPalettes.size(); i++) {
    QAction *a = noRole(palMenu->addAction(thermal::kPalettes[i].name));
    a->setCheckable(true);
    palGroup->addAction(a);
    connect(a, &QAction::triggered, this, [this, i] { view_.palette = i; });
    palActs.push_back(a);
  }
  palMenu->addSeparator();
  noRole(palMenu->addAction("Next Palette", QKeySequence("P"), this,
                            [this] { view_.palette = (view_.palette + 1) % (int)thermal::kPalettes.size(); }));
  refreshers_.push_back([=] { for (int i = 0; i < (int)palActs.size(); i++) palActs[i]->setChecked(i == view_.palette); });

  auto toggle = [&](const QString &title, bool thermal::View::*field, const char *key) {
    QAction *a = noRole(opt->addAction(title));
    a->setCheckable(true);
    if (key) a->setShortcut(QKeySequence(key));
    connect(a, &QAction::triggered, this, [this, field] { view_.*field = !(view_.*field); });
    refreshers_.push_back([=] { QSignalBlocker b(a); a->setChecked(view_.*field); });
  };
  opt->addSeparator();
  toggle("Automatic Colour Range", &thermal::View::auto_range, "A");
  toggle("Sharpen", &thermal::View::sharpen, "S");
  toggle("Outlines", &thermal::View::outlines, "E");
  toggle("Hottest / Coldest Markers", &thermal::View::markers, "H");
  toggle("Wide Frame", &thermal::View::wide, "G");
  QAction *tisrAct = noRole(opt->addAction("TISR (AI Super-Resolution)"));
  tisrAct->setCheckable(true);
  tisrAct->setShortcut(QKeySequence("U"));
  connect(tisrAct, &QAction::triggered, this, [this] { setTisr(!view_.tisr); });
  refreshers_.push_back([=] { QSignalBlocker b(tisrAct); tisrAct->setChecked(view_.tisr); tisrAct->setEnabled(view_.camera_image); });
  opt->addSeparator();
  noRole(opt->addAction("Shutter (Recalibrate)", QKeySequence("T"), this, &MainWindow::cameraShutter));
  noRole(opt->addAction("Clear Pinned Points", QKeySequence("C"), this, [this] { view_.pins.clear(); }));
  opt->addSeparator();
  noRole(opt->addAction("Display Settings...", this, [this] { showDialog(display_dlg_, "Display Settings", &MainWindow::buildDisplayGroup); }));
  noRole(opt->addAction("Camera Settings...", this, [this] { showDialog(camera_dlg_, "Camera Settings", &MainWindow::buildCameraGroup); }));
  opt->addSeparator();
  QAction *side = noRole(opt->addAction("Show Side Panel"));
  side->setCheckable(true);
  side->setChecked(true);
  side->setShortcut(QKeySequence("Ctrl+B"));
  connect(side, &QAction::toggled, side_, &QWidget::setVisible);

  QMenu *about = menuBar()->addMenu("&About");
  noRole(about->addAction("About Thermal Viewer...", this, &MainWindow::aboutApp));
  noRole(about->addAction("Camera Information...", this, &MainWindow::cameraInfo));
  noRole(about->addAction("Thermal Viewer Help", this, [this] { showHelp(); }));
  noRole(about->addAction("Third-Party Licences...", this, [this] { showHelp("licenses.html"); }));
  noRole(about->addAction("About Qt...", qApp, &QApplication::aboutQt));

  // Single-key adjustments (listed in Help and About). Menu items above have their own keys.
  auto key = [this](const char *k, std::function<void()> fn) { new QShortcut(QKeySequence(k), this, fn); };
  key(",", [this] { cameraChange([](Settings &s) { s.emissivity = std::clamp(s.emissivity - 1, 1, 100); }); });
  key(".", [this] { cameraChange([](Settings &s) { s.emissivity = std::clamp(s.emissivity + 1, 1, 100); }); });
  key("-", [this] { cameraChange([](Settings &s) { s.distance = std::clamp(s.distance - 10, 30, 2000); }); });
  key("=", [this] { cameraChange([](Settings &s) { s.distance = std::clamp(s.distance + 10, 30, 2000); }); });
  key("9", [this] { cameraChange([](Settings &s) { s.env = std::clamp(s.env - 1, -20.0, 60.0); }); });
  key("0", [this] { cameraChange([](Settings &s) { s.env = std::clamp(s.env + 1, -20.0, 60.0); }); });
  key("R", [this] { cameraChange([](Settings &s) { s.range = (s.range + 1) % 3; }); });
  key("K", [this] { cameraChange([](Settings &s) { s.contrast = std::clamp(s.contrast - 5, 0, 100); }); });
  key("L", [this] { cameraChange([](Settings &s) { s.contrast = std::clamp(s.contrast + 5, 0, 100); }); });
  key("N", [this] { cameraChange([](Settings &s) { s.detail = std::clamp(s.detail - 10, 0, 100); }); });
  key("M", [this] { cameraChange([](Settings &s) { s.detail = std::clamp(s.detail + 10, 0, 100); }); });
  key("[", [this] { view_.trim -= 0.5; });
  key("]", [this] { view_.trim += 0.5; });
  key("Q", [] { QApplication::quit(); });
}

void MainWindow::refreshUi() {
  for (auto &r : refreshers_) r();
}

// ------------------------------------------------------------------------------------------------ frames
void MainWindow::connectCamera() {
  std::string err;
  source_ = "no camera";
  if (camera_.open(err)) {
    source_ = "camera";
    seen_ = 0;
    image_->setPlaceholder("Waiting for the camera...");
    statusBar()->showMessage(err.empty() ? "Camera connected" : QString::fromStdString(err));
  } else {
    image_->setPlaceholder(QString::fromStdString(err) + "\n\nFile > Open Capture... shows a saved recording.");
    statusBar()->showMessage(QString::fromStdString(err));
    if (camera_.needs_admin()) {
      QMessageBox box(this);
      box.setWindowTitle("Camera Permission");
      box.setText("Thermal Viewer needs administrator permission to use the camera.");
      box.setInformativeText("macOS only lets an administrator take a USB camera over from the system's own driver. "
                             "Thermal Viewer will restart and macOS will ask for your password.");
      QPushButton *restart = box.addButton("Restart as Administrator", QMessageBox::AcceptRole);
      box.addButton("Not Now", QMessageBox::RejectRole);
      box.exec();
      if (box.clickedButton() == restart) restartAsAdmin();
    }
  }
}

// Starts a second copy as root through the standard macOS password prompt, then quits this one.
// The real user's name and IDs are passed on so snapshots still go to their Desktop, owned by them.
void MainWindow::restartAsAdmin() {
  QString exe = QCoreApplication::applicationFilePath();
  auto shq = [](QString s) { return "'" + s.replace("'", "'\\''") + "'"; };   // shell single-quote
  passwd *pw = getpwuid(getuid());
  QString user = pw ? QString(pw->pw_name) : QString();
  QString cmd = QString("SUDO_USER=%1 SUDO_UID=%2 SUDO_GID=%3 %4 >/dev/null 2>&1 &")
                    .arg(shq(user)).arg(getuid()).arg(getgid()).arg(shq(exe));
  QString esc = cmd;
  esc.replace("\\", "\\\\").replace("\"", "\\\"");               // AppleScript string escaping
  QString script = QString("do shell script \"%1\" with prompt \"Thermal Viewer needs to use the thermal camera.\" "
                           "with administrator privileges").arg(esc);
  QProcess p;
  p.start("/usr/bin/osascript", {"-e", script});
  p.waitForFinished(-1);
  if (p.exitCode() == 0) {
    camera_.close();
    QApplication::quit();
  } else {
    statusBar()->showMessage("Administrator permission was not given, so the camera is not connected.", 8000);
  }
}

// Called every 15 ms. Takes the newest frame, if there is one, and redraws.
void MainWindow::tick() {
  bool got = false;
  if (!file_frames_.empty()) {
    static qint64 last = 0;
    qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now - last >= 40) {   // play saved captures at 25 frames per second
      last = now;
      frame_ = file_frames_[file_index_++ % file_frames_.size()];
      got = true;
    }
  } else if (camera_.is_open()) {
    got = camera_.latest(frame_, seen_);
  }

  if (got) {
    cv::Mat cur;
    cv::Mat(thermal::kGrid, thermal::kGrid, CV_16U, frame_.data() + thermal::kHeaderBytes).convertTo(cur, CV_32F);
    if (ema_.empty() || ema_.size() != cur.size()) ema_ = cur.clone();
    else {
      // Motion-adaptive smoothing (an exponential moving average with a per-pixel weight):
      //   w = |new - average| / 64, i.e. the change in degC, kept between (1 - smoothing) and 1.
      // A steady pixel (change well under 1 degC) gets the small weight and is averaged over many
      // frames, so noise disappears; a pixel that changes by a degree or more gets weight 1 and
      // follows immediately, so moving objects do not leave trails.
      cv::Mat w = cv::abs(cur - ema_) / 64.0;
      cv::min(cv::max(w, 1.0 - view_.smoothing), 1.0, w);
      ema_ = w.mul(cur) + (1 - w).mul(ema_);
    }
    temps_ = thermal::temperatures(ema_, view_);
    cv::Mat enhanced;
    bool useSr = view_.tisr && view_.camera_image;
    if (useSr) {
      upscaler_->submit(thermal::camera_picture(frame_));   // processed in the background; newest frame wins
      if (!upscaler_->result(enhanced)) enhanced.release();
    }
    cv::Mat bgr = thermal::render(frame_, ema_, view_, stats_, useSr ? &enhanced : nullptr);
    image_->setImage(QImage(bgr.data, bgr.cols, bgr.rows, (int)bgr.step, QImage::Format_BGR888).copy());
    have_frame_ = true;

    frames_counted_++;
    qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now - rate_since_ >= 1000) {
      fps_ = frames_counted_ * 1000.0 / std::max<qint64>(1, now - rate_since_);
      frames_counted_ = 0;
      rate_since_ = now;
    }
  }

  if (have_frame_ && !temps_.empty()) {
    auto deg = [](double t) { return QString("%1 °C").arg(t, 0, 'f', 1); };
    cursor_->setText(cursor_valid_ ? deg(temps_.at<float>(cursor_cell_)) : "-");
    hottest_->setText(deg(stats_.tmax));
    coldest_->setText(deg(stats_.tmin));
    centre_->setText(deg(stats_.tcenter));
    rate_->setText(QString("%1 fps").arg(fps_, 0, 'f', 0));
  }
  tisrstate_->setText(!view_.camera_image && view_.tisr ? "camera image view only"
                                                       : QString::fromStdString(upscaler_->status()));
  thermal::Controls *c = camera_.controls();
  camstate_->setText(!file_frames_.empty() ? "playing a saved capture"
                     : !camera_.is_open()  ? "not connected"
                     : !c                  ? "settings unavailable"
                                           : QString::fromStdString(c->message()));
  refreshUi();
}

void MainWindow::setTisr(bool on) {
  view_.tisr = on;
  upscaler_->setEnabled(on);
  statusBar()->showMessage(on ? "TISR on: the picture now updates as fast as the AI model runs (about 5 per second). "
                                "Readings still update at full speed."
                              : "TISR off", 6000);
}

void MainWindow::cameraChange(std::function<void(Settings &)> fn) {
  if (camera_.controls()) camera_.controls()->change(fn);
}

void MainWindow::cameraShutter() {
  if (camera_.controls() && camera_.controls()->ready()) camera_.controls()->shutter();
}

// ------------------------------------------------------------------------------------------------ files
QString MainWindow::saveLocation(const QString &name) const {
  QString dir;
  if (const char *u = getenv("SUDO_USER")) {   // running under sudo: save in the real user's Desktop, not root's
    if (passwd *pw = getpwnam(u)) dir = QString(pw->pw_dir) + "/Desktop";
  }
  if (dir.isEmpty() || !QDir(dir).exists()) dir = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
  return dir + "/" + name;
}

void MainWindow::giveFileToUser(const QString &path) const {
  const char *uid = getenv("SUDO_UID"), *gid = getenv("SUDO_GID");
  if (uid && gid) (void)!chown(QFile::encodeName(path).constData(), (uid_t)atoi(uid), (gid_t)atoi(gid));
}

void MainWindow::openCapture() {
  QString path = QFileDialog::getOpenFileName(this, "Open Capture", saveLocation(""), "Captures (*.bin *.raw);;All files (*)");
  if (!path.isEmpty()) loadCapture(path);
}

bool MainWindow::loadCapture(const QString &path) {
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly)) { QMessageBox::warning(this, "Open Capture", "Could not open " + path); return false; }
  QByteArray all = f.readAll();
  int n = all.size() / thermal::kFrameBytes;
  if (n < 1) {
    QMessageBox::warning(this, "Open Capture",
                         QString("This file is not a capture from this camera: it needs frames of %1 bytes.").arg(thermal::kFrameBytes));
    return false;
  }
  file_frames_.clear();
  for (int i = 0; i < n; i++) {
    auto *p = reinterpret_cast<const uint8_t *>(all.constData()) + (size_t)i * thermal::kFrameBytes;
    file_frames_.emplace_back(p, p + thermal::kFrameBytes);
  }
  file_index_ = 0;
  ema_.release();
  source_ = QFileInfo(path).fileName();
  camera_.close();
  statusBar()->showMessage(QString("Playing %1 (%2 frames). File > Connect Camera returns to the live camera.").arg(source_).arg(n));
  return true;
}

// Qt's own PNG writer is broken in this Homebrew Qt (built against old libpng headers), so OpenCV writes images.
bool MainWindow::writeImage(const QImage &img, const QString &path) {
  QImage bgr = img.convertToFormat(QImage::Format_BGR888);
  cv::Mat m(bgr.height(), bgr.width(), CV_8UC3, (void *)bgr.constBits(), (size_t)bgr.bytesPerLine());
  try { return cv::imwrite(QFile::encodeName(path).toStdString(), m); } catch (const cv::Exception &) { return false; }
}

void MainWindow::saveSnapshot() {
  if (!have_frame_) { QMessageBox::information(this, "Save Snapshot", "There is no picture yet."); return; }
  QImage img = image_->image();
  QString name = "thermal-" + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss") + ".png";
  QString path = QFileDialog::getSaveFileName(this, "Save Snapshot", saveLocation(name), "PNG image (*.png);;JPEG image (*.jpg)");
  if (path.isEmpty()) return;
  if (!writeImage(img, path)) { QMessageBox::warning(this, "Save Snapshot", "Could not save " + path); return; }
  giveFileToUser(path);
  statusBar()->showMessage("Saved " + path, 5000);
}

void MainWindow::saveCsv() {
  if (temps_.empty()) { QMessageBox::information(this, "Save Temperatures", "There are no readings yet."); return; }
  cv::Mat t = temps_.clone();
  QString name = "thermal-" + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss") + ".csv";
  QString path = QFileDialog::getSaveFileName(this, "Save Temperatures as CSV", saveLocation(name), "CSV (*.csv)");
  if (path.isEmpty()) return;
  QFile f(path);
  if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) { QMessageBox::warning(this, "Save Temperatures", "Could not save " + path); return; }
  QTextStream out(&f);
  for (int y = 0; y < t.rows; y++) {
    for (int x = 0; x < t.cols; x++) out << (x ? "," : "") << QString::number(t.at<float>(y, x), 'f', 2);
    out << "\n";
  }
  f.close();
  giveFileToUser(path);
  statusBar()->showMessage(QString("Saved %1 (96 x 96 readings in °C)").arg(path), 5000);
}

// ------------------------------------------------------------------------------------------------ help and about
void MainWindow::showHelp(const QString &page) {
  if (!help_) help_ = new HelpWindow(this);
  help_->showPage(page);
  help_->show();
  help_->raise();
  help_->activateWindow();
}

void MainWindow::aboutApp() {
  QMessageBox::about(this, "About Thermal Viewer",
      "<h3>Thermal Viewer 1.0</h3>"
      "<p>Live view and settings for the Topdon TC001 Mini thermal camera (HIKMICRO module, USB 2BDF:0102).</p>"
      "<p>The picture is the camera's own processed image, coloured like the TopInfrared app does. "
      "Temperatures come from the camera's 96 x 96 reading grid (°C = code / 64 - 50.15).</p>"
      "<p>Camera settings use the camera's own command protocol, worked out from the TopInfrared app. "
      "Only commands the app itself sends are used. Firmware update and calibration are not included.</p>"
      "<p><b>Keys:</b> click = pin a point, C = clear pins, P = palette, V = picture, A = auto range, "
      "S = sharpen, E = outlines, H = markers, G = wide frame, U = TISR (AI super-resolution), [ ] = trim, "
      ", . = emissivity, - = = distance, 9 0 = room temperature, R = range, K L = contrast, "
      "N M = detail, T = shutter, Q = quit.</p>"
      "<p>TISR uses the Real-ESRGAN general x4 v3 model (Xintao Wang et al., BSD-3-Clause licence).</p>"
      "<p>Not affiliated with, or endorsed by, Topdon or HIKMICRO. Product names are used only to say which "
      "camera this works with. Built with Qt, OpenCV and libuvc; see About > Third-Party Licences.</p>");
}

void MainWindow::cameraInfo() {
  thermal::Controls *c = camera_.controls();
  if (!c) { QMessageBox::information(this, "Camera Information", "No camera is connected."); return; }
  thermal::DeviceInfo d = c->info();
  if (d.firmware.empty() && d.factory_json.empty()) {
    QMessageBox::information(this, "Camera Information", "The camera information has not been read yet. Try again in a moment.");
    return;
  }
  QJsonObject j = QJsonDocument::fromJson(QByteArray::fromStdString(d.factory_json)).object();
  auto row = [](const QString &k, const QString &v) { return QString("<tr><td><b>%1</b></td><td>%2</td></tr>").arg(k, v.toHtmlEscaped()); };
  QString html = "<table cellspacing=6>";
  html += row("Model", j.value("model").toString());
  html += row("Serial number", j.value("sn").toString());
  html += row("Factory date", j.value("timestamp").toString());
  html += row("RN", j.value("rn").toString());
  html += row("GUID", j.value("guid").toString());
  html += row("Firmware", QString::fromStdString(d.firmware));
  html += row("Hardware", QString::fromStdString(d.hardware));
  html += row("Module type", QString::fromStdString(d.type));
  html += row("Module serial", QString::fromStdString(d.module_serial));
  html += row("Module ID", QString::fromStdString(d.module_id));
  html += row("Device ID", QString::fromStdString(d.device_id));
  html += "</table>";
  QMessageBox box(this);
  box.setWindowTitle("Camera Information");
  box.setTextFormat(Qt::RichText);
  box.setText(html);
  box.exec();
}
