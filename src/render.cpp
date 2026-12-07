// render.cpp - drawing a frame. See render.h for the two views and the coordinate system.
//
// Steps in render():
//   1. Temperatures: codes -> degC, plus a light spatial blur (ts) used for colouring and outlines.
//   2. A grey 720 x 720 picture: either the camera's own picture enlarged (or the TISR result), or the
//      temperature grid scaled to 0..255 over the colour range and enlarged.
//   3. Optional sharpening, then the palette.
//   4. Overlays: outlines (temperature map only), hottest/coldest markers, pinned points.
//   5. Optional wide frame, then the colour bar with its end temperatures.
#include "render.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <opencv2/imgproc.hpp>

#include "camera.h"

namespace thermal {

// "Iron" is OpenCV's Inferno map, close to the iron palette of thermal cameras.
const std::vector<Palette> kPalettes = {
    {"Rainbow", cv::COLORMAP_JET},   {"Turbo", cv::COLORMAP_TURBO}, {"Iron", cv::COLORMAP_INFERNO},
    {"Hot", cv::COLORMAP_HOT},       {"Plasma", cv::COLORMAP_PLASMA}, {"White hot", -1},
    {"Black hot", -2},
};

static const double K = kPicture / double(kGrid);   // picture pixels per grid cell

static std::string fmt(const char *f, ...) {
  char s[128]; va_list ap; va_start(ap, f); vsnprintf(s, sizeof s, f, ap); va_end(ap); return s;
}

// White text with a black outline, readable on any palette colour.
static void text(cv::Mat &img, const std::string &s, cv::Point p, double scale = 0.6) {
  cv::putText(img, s, p, cv::FONT_HERSHEY_SIMPLEX, scale, {0, 0, 0}, 4, cv::LINE_AA);
  cv::putText(img, s, p, cv::FONT_HERSHEY_SIMPLEX, scale, {255, 255, 255}, 2, cv::LINE_AA);
}

// A reading next to a marker, kept inside the picture.
static void label(cv::Mat &img, const std::string &s, double x, double y) {
  int base = 0; cv::Size sz = cv::getTextSize(s, cv::FONT_HERSHEY_SIMPLEX, 0.6, 2, &base);
  int xx = (int)std::clamp(x + 10, 4.0, (double)(kPicture - sz.width - 4));
  int yy = (int)std::clamp(y - 8, (double)sz.height + 4, (double)(kPicture - 8));
  text(img, s, {xx, yy});
}

// p-th percentile (0..100) of a CV_32F matrix. Used for the automatic colour range, so a few
// extreme pixels do not squash everything else into one colour.
static float percentile(const cv::Mat &m, double p) {
  std::vector<float> v(m.begin<float>(), m.end<float>());
  size_t k = std::min(v.size() - 1, (size_t)(p / 100.0 * (v.size() - 1) + 0.5));
  std::nth_element(v.begin(), v.begin() + k, v.end());
  return v[k];
}

// Grey 0..255 -> BGR using a palette (see Palette::map).
static cv::Mat colourise(const cv::Mat &grey, int map) {
  cv::Mat out;
  if (map >= 0) cv::applyColorMap(grey, out, map);
  else if (map == -1) cv::cvtColor(grey, out, cv::COLOR_GRAY2BGR);
  else { cv::Mat inv = 255 - grey; cv::cvtColor(inv, out, cv::COLOR_GRAY2BGR); }
  return out;
}

cv::Mat temperatures(const cv::Mat &raw, const View &v) { return raw * (1.0 / 64.0) + (-50.15 + v.trim); }

bool picture_to_grid(const View &v, double x, double y, cv::Point &cell) {
  if (v.wide) {
    double o = (kPicture - kPicture * kWideScale) / 2;
    x = (x - o) / kWideScale; y = (y - o) / kWideScale;
  }
  if (x < 0 || y < 0 || x >= kPicture || y >= kPicture) return false;
  cell = {std::min((int)(x / K), kGrid - 1), std::min((int)(y / K), kGrid - 1)};
  return true;
}

cv::Mat camera_picture(const std::vector<uint8_t> &frame) {
  // YUYV stores Y0 U Y1 V ...; viewed as 2-channel bytes, channel 0 is the brightness of every pixel.
  // The colour bytes are all 128 (grey), so brightness is the whole picture.
  cv::Mat yuv(kCamSize, kCamSize, CV_8UC2, (void *)(frame.data() + kFrameBytes - kCamBytes)), y;
  cv::extractChannel(yuv, y, 0);
  return y;
}

cv::Mat render(const std::vector<uint8_t> &frame, const cv::Mat &raw, const View &v, Stats &st, const cv::Mat *enhanced) {
  // 1. Temperatures and statistics.
  cv::Mat t = temperatures(raw, v);
  cv::Mat ts; cv::GaussianBlur(t, ts, {0, 0}, 0.8);
  cv::minMaxLoc(t, &st.tmin, &st.tmax, &st.pmin, &st.pmax);
  st.tcenter = t.at<float>(kGrid / 2, kGrid / 2);
  const int map = kPalettes[std::clamp(v.palette, 0, (int)kPalettes.size() - 1)].map;

  // 2. Grey picture at display size.
  cv::Mat up;
  if (v.camera_image) {
    // Like TopInfrared (HikSurfaceView.refresh): colour the camera's own processed white-hot picture.
    if (enhanced && !enhanced->empty())   // AI super-resolved picture: shrink 960 -> 720 keeping its detail
      cv::resize(*enhanced, up, {kPicture, kPicture}, 0, 0, cv::INTER_AREA);
    else
      cv::resize(camera_picture(frame), up, {kPicture, kPicture}, 0, 0, cv::INTER_CUBIC);
    st.bar_lo = st.tmin; st.bar_hi = st.tmax;   // brightest = hottest; the camera's grey scale is not linear
  } else {
    if (v.auto_range) { st.bar_lo = percentile(t, 1); st.bar_hi = percentile(t, 99); }
    else { st.bar_lo = v.manual_lo; st.bar_hi = v.manual_hi; }
    // Keep a minimum span so a uniform scene shows sensor noise as noise, not as a full rainbow.
    st.bar_hi = std::max(st.bar_hi, st.bar_lo + (v.auto_range ? 3.0 : 0.5));
    cv::Mat g; ts.convertTo(g, CV_8U, 255.0 / (st.bar_hi - st.bar_lo), -st.bar_lo * 255.0 / (st.bar_hi - st.bar_lo));
    cv::resize(g, up, {kPicture, kPicture}, 0, 0, cv::INTER_LANCZOS4);
  }

  // 3. Sharpen (unsharp mask: 1.5 x picture - 0.5 x blurred picture), then colour.
  if (v.sharpen) { cv::Mat b; cv::GaussianBlur(up, b, {0, 0}, 9); cv::addWeighted(up, 1.5, b, -0.5, 0, up); }
  cv::Mat img = colourise(up, map);

  // 4. Overlays.
  if (v.outlines && !v.camera_image) {
    // Temperature gradient (Sobel), enlarged; the strongest 10 % (at least 0.6 degC per cell) are
    // blended 45 % towards white with soft edges.
    cv::Mat gx, gy, m, mu; cv::Sobel(ts, gx, CV_32F, 1, 0); cv::Sobel(ts, gy, CV_32F, 0, 1);
    cv::magnitude(gx, gy, m); cv::resize(m, mu, {kPicture, kPicture}, 0, 0, cv::INTER_CUBIC);
    float th = std::max(percentile(mu, 90), 0.6f);
    cv::Mat mask = (mu > th); mask.convertTo(mask, CV_32F, 1.0 / 255); cv::GaussianBlur(mask, mask, {0, 0}, 1.2);
    cv::Mat f, a; img.convertTo(f, CV_32FC3);
    cv::merge(std::vector<cv::Mat>{mask, mask, mask}, a); a *= 0.45;
    f = f.mul(cv::Scalar(1, 1, 1) - a) + a * 255; f.convertTo(img, CV_8UC3);
  }
  if (v.markers) {   // a cross and reading at the centre of the hottest and coldest cells
    for (cv::Point p : {st.pmax, st.pmin}) {
      double cx = p.x * K + K / 2, cy = p.y * K + K / 2;
      cv::drawMarker(img, {(int)cx, (int)cy}, {255, 255, 255}, cv::MARKER_CROSS, 14, 2);
      label(img, fmt("%.1f", t.at<float>(p)), cx, cy);
    }
  }
  for (cv::Point p : v.pins) {       // a circle and live reading for every pinned point
    double cx = p.x * K + K / 2, cy = p.y * K + K / 2;
    cv::circle(img, {(int)cx, (int)cy}, 6, {255, 255, 255}, 2);
    label(img, fmt("%.1f", t.at<float>(p)), cx, cy);
  }

  // 5. Wide frame and colour bar.
  if (v.wide) {
    int n = (int)(kPicture * kWideScale), o = (kPicture - n) / 2;
    cv::Mat sm; cv::resize(img, sm, {n, n}, 0, 0, cv::INTER_AREA);
    img = cv::Mat(kPicture, kPicture, CV_8UC3, cv::Scalar(40, 40, 40));
    sm.copyTo(img(cv::Rect(o, o, n, n)));
    cv::rectangle(img, {o, o}, {o + n - 1, o + n - 1}, {200, 200, 200}, 1);
  }
  cv::Mat ramp(kPicture, kBar, CV_8U);
  for (int r = 0; r < kPicture; r++) ramp.row(r).setTo(255 - r * 255 / (kPicture - 1));   // hot at the top
  cv::Mat bar = colourise(ramp, map), out;
  cv::hconcat(img, bar, out);
  text(out, fmt("%.1f", st.bar_hi), {kPicture + 4, 24}, 0.55);
  text(out, fmt("%.1f", st.bar_lo), {kPicture + 4, kPicture - 10}, 0.55);
  return out;
}

}  // namespace thermal
