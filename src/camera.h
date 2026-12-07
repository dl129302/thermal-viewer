// camera.h - talking to the Topdon TC001 Mini (HIKMICRO thermal module, USB 2BDF:0102).
//
// Two classes:
//   Camera    opens the camera with libuvc, starts the video stream and keeps the newest frame.
//   Controls  reads the camera's settings and applies changes on a background thread, using the
//             protocol in hik_proto.h.
//
// The video format
// ----------------
// The camera offers several UVC formats. Thermal Viewer uses the one the TopInfrared app uses:
// YUYV, reported as 8642 x 8 pixels at 25 frames per second. It is not really a picture of that size;
// each 138,272-byte "frame" is a container:
//
//   bytes 0 .. 4639        header (magic, sizes, frame rate, a timestamp) - not needed
//   bytes 4640 .. 23071    96 x 96 temperature codes, 16-bit little-endian, row by row
//   last 115,200 bytes     the camera's own processed picture, 240 x 240 YUYV, grey "white hot"
//
// Temperature codes convert to degrees Celsius as code / 64 - 50.15 (see render.h). The camera applies
// emissivity, distance and room temperature itself, so changing those settings changes the codes.
//
// Threads
// -------
// libuvc delivers frames on its own thread (Camera::on_frame); the window copies the newest one with
// Camera::latest(). Camera settings are slow USB control transfers (tens of milliseconds each), so they
// run on the Controls worker thread and never hold up the picture.
#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// libuvc types, declared here so this header does not pull in libuvc.h.
struct uvc_context;
struct uvc_device_handle;
struct uvc_frame;

namespace thermal {

constexpr int kFrameBytes = 138272;          // one frame of the 8642x8 YUYV format
constexpr int kHeaderBytes = 4640;           // frame header, before the temperature grid
constexpr int kGrid = 96;                    // temperature grid is kGrid x kGrid 16-bit codes
constexpr int kCamSize = 240;                // camera's own white-hot picture, kCamSize x kCamSize YUYV, at the end
constexpr int kCamBytes = kCamSize * kCamSize * 2;

// The camera settings Thermal Viewer shows and changes (the same ones the TopInfrared app changes).
struct Settings {
  int emissivity = 95;    // x 100: 95 means 0.95. How well the surface radiates heat (1..100)
  int distance = 30;      // centimetres from the camera to the object (30..2000)
  int contrast = 50;      // contrast of the camera's picture (0..100); does not affect temperatures
  int detail = 50;        // local-detail enhancement of the camera's picture (0..100); does not affect temperatures
  int range = 0;          // temperature range: 0 automatic, 1 normal (low temperatures), 2 high temperatures
  double env = 20.0;      // room (environment) temperature in degrees C, used for reflection correction
};

// Identity of the connected camera, for About > Camera Information.
struct DeviceInfo {
  std::string firmware, hardware, type, module_serial, module_id, device_id;   // HIKMICRO module
  std::string factory_json;   // Topdon's record: {"sn", "model", "rn", "guid", "timestamp"}
};

// Reads the camera's settings once, then applies changes on a worker thread, one USB command at a time.
//
// The window calls change() as often as it likes (for example on every step while a slider is dragged).
// Changes only update the wanted settings; the worker sends the difference between what is wanted and
// what the camera last reported, then reads the settings back. So a burst of slider movements becomes a
// few commands with the final value, never a queue of stale ones. If the camera refuses a change, the
// wanted value snaps back to what the camera reports.
class Controls {
 public:
  explicit Controls(uvc_device_handle *h);   // starts the worker; the handle must outlive this object
  ~Controls();                               // stops the worker (waits for a command in progress)

  bool ready();                  // true once the settings have been read from the camera
  Settings shown();              // what the camera reports, with any not-yet-sent changes applied
  std::string message();         // short status for the window: "ready", "sending...", "contrast: ok", errors
  DeviceInfo info();             // empty until the worker has read it

  // Changes wanted settings: fn receives the current wanted Settings to modify. Ignored until ready().
  template <class Fn> void change(Fn fn) {
    { std::lock_guard<std::mutex> l(mu_); if (!have_) return; fn(want_); }
    cv_.notify_all();
  }
  void shutter();                // asks for one shutter (flat-field) correction

 private:
  void run();                    // the worker thread
  bool pending() const;          // wanted settings differ from the camera's (caller holds mu_)
  bool read_state(Settings &s);  // reads all shown settings from the camera (worker thread only)

  uvc_device_handle *h_;
  std::mutex mu_;                // guards everything below
  std::condition_variable cv_;   // wakes the worker for a change, a shutter request or quit
  Settings cam_, want_;          // last read from the camera / wanted by the user
  DeviceInfo info_;
  bool have_ = false, busy_ = false, shutter_ = false, quit_ = false;
  std::string msg_ = "reading camera settings...";
  std::thread worker_;           // declared last so it starts after the members it uses
};

// The camera connection: video frames plus (when the camera speaks protocol 2.0) a Controls object.
class Camera {
 public:
  ~Camera();
  // Finds and opens the camera and starts streaming. On failure returns false with a message for the
  // user in `error`; on success `error` may still hold a warning (camera settings unavailable).
  bool open(std::string &error);
  void close();                                            // safe to call when not open
  bool is_open() const { return h_ != nullptr; }
  bool needs_admin() const { return needs_admin_; }        // last open() failed for lack of root rights
  bool latest(std::vector<uint8_t> &out, uint64_t &seen);  // copies the newest frame if newer than `seen`
  Controls *controls() { return controls_.get(); }         // null when settings are unavailable

 private:
  static void on_frame(uvc_frame *f, void *self);          // libuvc callback, on libuvc's thread
  uvc_context *ctx_ = nullptr;
  uvc_device_handle *h_ = nullptr;
  std::unique_ptr<Controls> controls_;
  bool needs_admin_ = false;
  std::mutex mu_;                                          // guards frame_
  std::vector<uint8_t> frame_ = std::vector<uint8_t>(kFrameBytes);
  std::atomic<uint64_t> seq_{0};                           // counts frames received
};

}  // namespace thermal
