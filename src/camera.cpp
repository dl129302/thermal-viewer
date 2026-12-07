// camera.cpp - see camera.h for the video format and the threading model.
#include "camera.h"

#include <cstdarg>
#include <cstring>
#include <unistd.h>

#include "../hik_proto.h"

namespace thermal {

// ================================================================== Controls

Controls::Controls(uvc_device_handle_t *h) : h_(h), worker_([this] { run(); }) {}

Controls::~Controls() {
  { std::lock_guard<std::mutex> l(mu_); quit_ = true; }
  cv_.notify_all();
  worker_.join();
}

bool Controls::ready() { std::lock_guard<std::mutex> l(mu_); return have_; }
Settings Controls::shown() { std::lock_guard<std::mutex> l(mu_); return want_; }
DeviceInfo Controls::info() { std::lock_guard<std::mutex> l(mu_); return info_; }
std::string Controls::message() {
  std::lock_guard<std::mutex> l(mu_);
  return busy_ || pending() ? "sending..." : msg_;
}
void Controls::shutter() { { std::lock_guard<std::mutex> l(mu_); shutter_ = true; } cv_.notify_all(); }

bool Controls::pending() const {
  return have_ && (want_.emissivity != cam_.emissivity || want_.distance != cam_.distance || want_.env != cam_.env ||
                   want_.range != cam_.range || want_.contrast != cam_.contrast || want_.detail != cam_.detail);
}

// Turns a status from hik_set() into a message: 0 ok, -1 USB failure, otherwise the camera's error code.
static std::string result(const char *what, int st) {
  char s[120];
  if (st == 0) snprintf(s, sizeof s, "%s: ok", what);
  else if (st < 0) snprintf(s, sizeof s, "error, %s: transfer failed", what);
  else snprintf(s, sizeof s, "error, %s: camera status 0x%02x", what, st);
  return s;
}

bool Controls::read_state(Settings &s) {
  uint8_t w[512], e[512];
  if (hik_get_therm(h_, w)) return false;
  s.emissivity = (int)hik_u32(w + T_EMISSIVITY);
  s.distance = (int)hik_u32(w + T_DISTANCE);
  s.env = ((int32_t)hik_u32(w + T_ENV_TEMP)) / 100.0 - 100.0;        // stored as (degC + 100) x 100
  s.range = w[T_AUTORANGE] == 1 ? 0 : (w[T_RANGE] == 3 ? 2 : 1);
  s.contrast = hik_get_contrast(h_);
  s.detail = hik_get_enh(h_, e) == 0 ? e[E_LSE_LEVEL] : -1;
  return true;
}

void Controls::run() {
  // 1. Identity (read once; shown in About > Camera Information).
  DeviceInfo info;
  hik_device_info d;
  if (hik_get_device_info(h_, &d) == 0) {
    info.firmware = d.firmware; info.hardware = d.hardware; info.type = d.type;
    info.module_serial = d.serial; info.module_id = d.module_id; info.device_id = d.device_id;
  }
  char json[1024];
  if (hik_get_manage(h_, json, sizeof json) == 0) info.factory_json = json;

  // 2. Current settings. Until this succeeds the window keeps the camera controls greyed out.
  Settings s;
  bool ok0 = read_state(s);
  {
    std::lock_guard<std::mutex> l(mu_);
    info_ = info;
    if (!ok0) { msg_ = "could not read camera settings"; return; }
    cam_ = want_ = s; have_ = true; msg_ = "ready";
  }

  // 3. Apply changes until asked to quit. One command per pass, in a fixed order (temperature
  //    settings, contrast, detail); anything still different is picked up on the next pass.
  for (;;) {
    Settings w; bool shut;
    {
      std::unique_lock<std::mutex> l(mu_);
      cv_.wait(l, [this] { return quit_ || shutter_ || pending(); });
      if (quit_) return;
      w = want_; s = cam_; shut = shutter_; shutter_ = false; busy_ = true;
    }
    std::string r;
    if (shut) {
      r = result("shutter", hik_shutter(h_));
    } else if (w.emissivity != s.emissivity || w.distance != s.distance || w.env != s.env || w.range != s.range) {
      // Emissivity, distance, room temperature and range share one 81-byte record: read it fresh,
      // change only our fields, write it back. Distance unit and the environment flag are set the
      // way the app sets them.
      uint8_t t[512];
      if (hik_get_therm(h_, t)) r = "error: could not read temperature settings";
      else {
        hik_put32(t + T_EMISSIVITY, w.emissivity);
        t[T_DIST_UNIT] = 2; hik_put32(t + T_DISTANCE, w.distance);
        t[T_ENV_ENABLE] = 2; hik_put32(t + T_ENV_TEMP, (uint32_t)((w.env + 100) * 100 + 0.5));
        if (w.range == 0) t[T_AUTORANGE] = 1;
        else { t[T_AUTORANGE] = 0; t[T_RANGE] = w.range == 2 ? 3 : 2; }
        r = result("temperature settings", hik_set_therm(h_, t));
      }
    } else if (w.contrast != s.contrast) {
      r = result("contrast", hik_set_contrast(h_, w.contrast));
    } else if (w.detail != s.detail) {
      uint8_t e[512];   // detail lives in the 25-byte enhancement record: read, change one byte, write
      if (hik_get_enh(h_, e)) r = "error: could not read image settings";
      else { e[E_LSE_LEVEL] = (uint8_t)w.detail; r = result("detail", hik_set_enh(h_, e)); }
    }

    // Read back what the camera now holds, so the window shows the truth.
    Settings now;
    bool ok = read_state(now);
    std::lock_guard<std::mutex> l(mu_);
    busy_ = false; msg_ = r;
    if (ok) cam_ = now;
    if (r.rfind("error", 0) == 0) {
      want_ = cam_;   // drop the change the camera refused
    } else if (ok && !shut) {
      // Accept what the camera reports for the fields we just sent, but keep any field the user
      // changed again while the command was in flight (want_ no longer equals w for that field).
      if (want_.emissivity == w.emissivity) want_.emissivity = cam_.emissivity;
      if (want_.distance == w.distance) want_.distance = cam_.distance;
      if (want_.env == w.env) want_.env = cam_.env;
      if (want_.range == w.range) want_.range = cam_.range;
      if (want_.contrast == w.contrast) want_.contrast = cam_.contrast;
      if (want_.detail == w.detail) want_.detail = cam_.detail;
    }
  }
}

// ================================================================== Camera

Camera::~Camera() { close(); }

// Called by libuvc on its own thread for every frame. Frames of the wrong size are ignored.
void Camera::on_frame(uvc_frame_t *f, void *self) {
  auto *c = static_cast<Camera *>(self);
  if (f->data_bytes != (size_t)kFrameBytes) return;
  std::lock_guard<std::mutex> l(c->mu_);
  memcpy(c->frame_.data(), f->data, kFrameBytes);
  c->seq_++;
}

bool Camera::open(std::string &error) {
  close();
  needs_admin_ = false;
  uvc_device_t *dev = nullptr;
  uvc_stream_ctrl_t ctrl;
  if (uvc_init(&ctx_, nullptr) < 0) { error = "Could not start the USB video library."; ctx_ = nullptr; return false; }
  if (uvc_find_device(ctx_, &dev, 0x2bdf, 0x0102, nullptr) < 0) { error = "Camera not found. Is it plugged in?"; close(); return false; }
  if (uvc_open(dev, &h_) < 0) {
    // On macOS the system camera driver holds the device; only root may detach it for libusb.
    h_ = nullptr;
    needs_admin_ = geteuid() != 0;
    error = needs_admin_ ? "Thermal Viewer needs administrator permission to use the camera."
                         : "Could not open the camera. Is another program using it?";
    close();
    return false;
  }
  // 8642 x 8 YUYV at 25 fps is the combined temperature + picture format (see camera.h).
  if (uvc_get_stream_ctrl_format_size(h_, &ctrl, UVC_FRAME_FORMAT_YUYV, 8642, 8, 25) < 0) { error = "The camera did not offer its temperature video format."; close(); return false; }
  if (uvc_start_streaming(h_, &ctrl, &Camera::on_frame, this, 0) < 0) { error = "Could not start the video stream."; close(); return false; }
  if (hik_check_version(h_) == 0) controls_.reset(new Controls(h_));
  else error = "The camera did not report protocol 2.0, so camera settings are disabled.";
  return true;
}

void Camera::close() {
  controls_.reset();   // stop the settings worker before the device goes away
  if (h_) { uvc_stop_streaming(h_); uvc_close(h_); h_ = nullptr; }
  if (ctx_) { uvc_exit(ctx_); ctx_ = nullptr; }
}

bool Camera::latest(std::vector<uint8_t> &out, uint64_t &seen) {
  if (seq_ == seen) return false;
  std::lock_guard<std::mutex> l(mu_);
  out = frame_;
  seen = seq_;
  return true;
}

}  // namespace thermal
