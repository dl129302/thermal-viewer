// render.h - turns one camera frame into the picture shown in the window.
//
// Two ways to draw the picture
// ----------------------------
// Camera image (default)  The camera sends its own processed 240 x 240 grey "white hot" picture with
//                         every frame. Like the TopInfrared app, Thermal Viewer colours that picture
//                         with a palette. It is sharp and low-noise because the camera's processor
//                         (contrast, detail, noise reduction) made it. Its grey levels are not a fixed
//                         temperature scale, so the colour bar just shows the coldest and hottest reading.
// Temperature map         Colours the 96 x 96 temperature grid directly, with a true temperature scale
//                         (automatic 1st-99th percentile, or a manual range). Blurrier, but every colour
//                         means a definite temperature.
//
// Readings (cursor, markers, pins) always come from the temperature grid, in either view.
//
// Coordinates
// -----------
// The rendered picture is kPicture x kPicture pixels, plus a kBar-wide colour bar on the right. Each grid
// cell covers kPicture / kGrid = 7.5 pixels. With "Wide frame" the picture is shrunk to kWideScale and
// centred, and picture_to_grid() undoes that for mouse positions.
#pragma once
#include <opencv2/core.hpp>
#include <string>
#include <vector>

namespace thermal {

constexpr int kPicture = 720;       // rendered picture is kPicture x kPicture, plus the colour bar
constexpr int kBar = 70;            // colour bar width
constexpr double kWideScale = 0.75; // picture size in the "Wide frame" view

// Temperature from a camera code. The app adds 14272 to the code and treats the result as
// Kelvin x 64, which works out to degC = code / 64 - 50.15.
inline double code_to_c(double code) { return code / 64.0 - 50.15; }

// A colour palette: map is an OpenCV colormap id, or -1 for white hot, -2 for black hot.
struct Palette { const char *name; int map; };
extern const std::vector<Palette> kPalettes;

// Everything the user can change about how the picture is drawn (none of it is sent to the camera).
struct View {
  int palette = 0;              // index into kPalettes
  bool camera_image = true;     // true: colour the camera's own processed picture, like the app
  bool tisr = false;            // AI super-resolution of the camera picture (like the app's TISR "High")
  bool auto_range = true;       // temperature map: scale colours to this frame's 1st..99th percentile
  double manual_lo = 15, manual_hi = 35;   // temperature map: fixed colour range when auto_range is off
  bool sharpen = false;         // unsharp mask on the enlarged picture
  bool outlines = true;         // temperature map: faint white lines where temperature changes sharply
  bool wide = false;            // shrink the picture to leave a border (easier to see the edges)
  bool markers = true;          // crosses with readings on the hottest and coldest points
  double trim = 0.0;            // degC added to every reading (to match a reference thermometer)
  double smoothing = 0.65;      // temporal noise smoothing of readings: 0 = none, 0.9 = strong
  std::vector<cv::Point> pins;  // pinned points, in grid coordinates
};

// Numbers worked out while rendering, for the readings panel.
struct Stats {
  double bar_lo = 0, bar_hi = 1;          // colour bar range in degC
  double tmin = 0, tmax = 0, tcenter = 0; // coldest, hottest and centre reading in degC
  cv::Point pmin, pmax;                   // grid cells of the coldest and hottest reading
};

// Draws one frame. raw: kGrid x kGrid CV_32F temperature codes (already smoothed over time).
// enhanced: optional super-resolved camera picture (8-bit grey, any size) to use instead of the
// 240 x 240 one. Returns a BGR image (kPicture + kBar) wide and kPicture high.
cv::Mat render(const std::vector<uint8_t> &frame, const cv::Mat &raw, const View &v, Stats &st,
               const cv::Mat *enhanced = nullptr);

// The camera's own 240 x 240 white-hot picture from a frame: the Y (brightness) bytes of the YUYV tail.
cv::Mat camera_picture(const std::vector<uint8_t> &frame);

// Temperatures in degC, including the user's trim, as a kGrid x kGrid CV_32F matrix.
cv::Mat temperatures(const cv::Mat &raw, const View &v);

// Maps a point in the rendered picture to a grid cell; false if the point is outside the picture.
bool picture_to_grid(const View &v, double x, double y, cv::Point &cell);

}  // namespace thermal
