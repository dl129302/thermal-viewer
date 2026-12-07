// upscaler.h - TISR-style AI super-resolution of the camera picture.
//
// The TopInfrared app's "TISR" (Thermal Image Super-Resolution) runs an AI model on the phone to make the
// picture look more detailed; nothing is sent to the camera. This is the Mac equivalent of its "High"
// setting: Real-ESRGAN (general x4 v3) run with OpenCV DNN on a worker thread.
//
// The camera's 240 x 240 picture goes in, a 960 x 960 picture comes out. Only the newest frame is
// processed, so the picture updates as fast as the model runs (about 5 per second on a desktop CPU) while
// the temperature readings keep updating at the full 25 per second. The model changes how the picture
// looks only; temperatures always come from the camera's 96 x 96 readings.
//
// The model file (models/realesr-general-x4v3.onnx, BSD-3-Clause, see models/README.txt) is loaded the
// first time TISR is switched on.
#pragma once
#include <condition_variable>
#include <mutex>
#include <opencv2/core.hpp>
#include <string>
#include <thread>

namespace thermal {

class Upscaler {
 public:
  enum class State { Off, Loading, Ready, Failed };
  explicit Upscaler(std::string model_path);   // does not load anything yet
  ~Upscaler();

  void setEnabled(bool on);              // loads the model the first time it is switched on
  bool enabled() const { return enabled_; }
  void submit(const cv::Mat &grey);      // 8-bit single channel; replaces any frame still waiting
  bool result(cv::Mat &out);             // newest 8-bit single-channel result; false if none yet
  State state();
  std::string status();                  // for the readout panel

 private:
  void run();
  std::string path_;
  bool enabled_ = false;
  std::mutex mu_;
  std::condition_variable cv_;
  cv::Mat pending_, result_;
  State state_ = State::Off;
  std::string error_;
  double ms_ = 0;
  bool quit_ = false, started_ = false;
  std::thread worker_;
};

}  // namespace thermal
