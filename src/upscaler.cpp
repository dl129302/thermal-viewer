// upscaler.cpp - TISR (AI super-resolution) worker. See upscaler.h.
//
// The model: Real-ESRGAN "general x4 v3" (SRVGGNetCompact, 1.2 million parameters), exported to ONNX.
// Input  float32 [1, 3, h, w], RGB in 0..1.  Output float32 [1, 3, 4h, 4w], same range.
// The camera picture is grey, so the grey image is copied into all three channels and the three output
// channels are averaged back to grey. The palette is applied afterwards by render().
//
// Runs on the CPU through OpenCV's DNN module (about 200 ms per 240 x 240 picture on an 8-core Intel
// desktop). One worker thread; if frames arrive faster than the model runs, older ones are skipped.
#include "upscaler.h"

#include <cstdio>
#include <opencv2/core/utility.hpp>
#include <opencv2/dnn.hpp>
#include <opencv2/imgproc.hpp>

namespace thermal {

Upscaler::Upscaler(std::string model_path) : path_(std::move(model_path)) {}

Upscaler::~Upscaler() {
  { std::lock_guard<std::mutex> l(mu_); quit_ = true; }
  cv_.notify_all();
  if (worker_.joinable()) worker_.join();
}

void Upscaler::setEnabled(bool on) {
  std::lock_guard<std::mutex> l(mu_);
  enabled_ = on;
  if (!on) { pending_.release(); result_.release(); return; }
  if (!started_) {
    started_ = true;
    state_ = State::Loading;
    worker_ = std::thread([this] { run(); });
  }
}

void Upscaler::submit(const cv::Mat &grey) {
  { std::lock_guard<std::mutex> l(mu_); if (!enabled_ || state_ == State::Failed) return; pending_ = grey.clone(); }
  cv_.notify_all();
}

bool Upscaler::result(cv::Mat &out) {
  std::lock_guard<std::mutex> l(mu_);
  if (!enabled_ || result_.empty()) return false;
  out = result_;
  return true;
}

Upscaler::State Upscaler::state() { std::lock_guard<std::mutex> l(mu_); return enabled_ ? state_ : State::Off; }

std::string Upscaler::status() {
  std::lock_guard<std::mutex> l(mu_);
  if (!enabled_) return "off";
  char s[160];
  switch (state_) {
    case State::Loading: return "loading the model...";
    case State::Failed: return "unavailable: " + error_;
    case State::Ready:
      if (ms_ <= 0) return "starting...";
      snprintf(s, sizeof s, "on, %.1f pictures/s", 1000.0 / ms_);
      return s;
    default: return "off";
  }
}

void Upscaler::run() {
  cv::dnn::Net net;
  try {
    net = cv::dnn::readNetFromONNX(path_);
    if (net.empty()) throw std::runtime_error("empty network");
  } catch (const std::exception &e) {
    std::lock_guard<std::mutex> l(mu_);
    state_ = State::Failed;
    error_ = "could not load " + path_;
    fprintf(stderr, "super-resolution: %s\n", e.what());
    return;
  }
  { std::lock_guard<std::mutex> l(mu_); state_ = State::Ready; }

  for (;;) {
    cv::Mat grey;
    {
      std::unique_lock<std::mutex> l(mu_);
      cv_.wait(l, [this] { return quit_ || !pending_.empty(); });
      if (quit_) return;
      grey = pending_;
      pending_.release();
    }
    try {
      int64 t0 = cv::getTickCount();
      cv::Mat rgb;
      cv::cvtColor(grey, rgb, cv::COLOR_GRAY2RGB);
      net.setInput(cv::dnn::blobFromImage(rgb, 1.0 / 255.0));   // [1,3,h,w], RGB 0..1
      cv::Mat out = net.forward();                                 // [1,3,4h,4w]
      int h = out.size[2], w = out.size[3];
      cv::Mat r(h, w, CV_32F, out.ptr<float>(0, 0)), g(h, w, CV_32F, out.ptr<float>(0, 1)), b(h, w, CV_32F, out.ptr<float>(0, 2));
      cv::Mat mean = (r + g + b) * (255.0 / 3.0), up;   // the input is grey, so the three channels agree
      mean.convertTo(up, CV_8U);                          // saturates to 0..255
      double ms = (cv::getTickCount() - t0) * 1000.0 / cv::getTickFrequency();
      std::lock_guard<std::mutex> l(mu_);
      if (enabled_) result_ = up;
      ms_ = ms_ <= 0 ? ms : ms_ * 0.8 + ms * 0.2;
    } catch (const std::exception &e) {
      std::lock_guard<std::mutex> l(mu_);
      state_ = State::Failed;
      error_ = "the model failed to run";
      fprintf(stderr, "super-resolution: %s\n", e.what());
      return;
    }
  }
}

}  // namespace thermal
