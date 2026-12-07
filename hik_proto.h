/* hik_proto.h - camera-settings protocol of the Topdon TC001 Mini (HIKMICRO thermal module, USB 2BDF:0102)
 *
 * The camera is a standard USB Video Class (UVC) camera. Besides the video stream it has a UVC
 * "extension unit" (unit 10, GUID {a29e7641-de04-47e3-8b2b-f4341aff003b}) through which settings are
 * read and written. HIKMICRO calls the scheme "protocol V2.0". It was worked out, for interoperability,
 * from how the TopInfrared Android app talks to the camera; see docs/PROTOCOL.md for the full write-up.
 *
 * How a command works
 * -------------------
 * The extension unit exposes numbered "selectors" (UVC controls). Selector 5 is a command switch:
 * writing [selector, sub-function] to it chooses which command the next transfer on that selector means.
 *
 *   read  (GET): SET_CUR sel 5 = [sel, sub]   ->  GET_LEN sel  ->  GET_CUR sel (that many bytes)
 *   write (SET): SET_CUR sel 5 = [sel, sub]   ->  GET_LEN sel  ->  SET_CUR sel = [channel, data..., zero padding]
 *                then poll selector 6 (status byte): 0 = accepted, 1 = busy, other = UVC error code
 *                (4 out of range, 7 invalid request, 9 unsupported sub-function).
 *
 * Byte 0 of every reply and every write is the channel number, always 1 on this camera. Multi-byte
 * numbers are little-endian.
 *
 * Safety
 * ------
 * Only the commands the official app sends during normal use are implemented here. Firmware update
 * (selector 16), factory calibration (selector 3, sub-functions 0x10 and 0x11) and the raw serial
 * passthrough (selector 1, sub-function 0x18) exist on the camera but are deliberately left out:
 * a mistake there could damage the camera.
 *
 * This is a C header of static functions so it can be used from both C (the hik_xu command-line tool)
 * and C++ (Thermal Viewer). All functions are blocking USB transfers; call them from one thread at a time.
 */
#ifndef HIK_PROTO_H
#define HIK_PROTO_H
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <libuvc/libuvc.h>

#define HIK_XU 10            /* extension unit number */
#define HIK_SEL_SWITCH 5     /* command switch selector */
#define HIK_SEL_STATUS 6     /* status byte of the last write */
#define HIK_CHANNEL 1        /* the camera's only video channel */
#define HIK_THERM_LEN 81     /* size of the thermometry settings record */
#define HIK_ENH_LEN 25       /* size of the image-enhancement settings record */

/* Little-endian 32-bit read and write helpers. */
static uint32_t hik_u32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static void hik_put32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

/* Length the camera reports for the selected command (UVC GET_LEN), limited to our 512-byte buffers. */
static int hik_len(uvc_device_handle_t *h, int sel) {
  int n = uvc_get_ctrl_len(h, HIK_XU, sel);
  return (n <= 0 || n > 512) ? 512 : n;
}

/* Status byte of the last write: 0 = accepted, 1 = busy, otherwise a UVC error code; -1 if unreadable. */
static int hik_status(uvc_device_handle_t *h) {
  uint8_t s = 0xff;
  if (uvc_get_ctrl(h, HIK_XU, HIK_SEL_STATUS, &s, 1, UVC_GET_CUR) < 0) return -1;
  return s;
}

/* Selects a command. The app builds [selector, sub-function, channel, 0] and sends as many bytes as
 * the switch selector's GET_LEN says (2 on this camera). Returns 0 on success, -1 on failure. */
static int hik_switch(uvc_device_handle_t *h, int sel, int sub) {
  uint8_t p[4] = { (uint8_t)sel, (uint8_t)sub, HIK_CHANNEL, 0 };
  int n = uvc_get_ctrl_len(h, HIK_XU, HIK_SEL_SWITCH);
  if (n <= 0 || n > 4) n = 2;
  return uvc_set_ctrl(h, HIK_XU, HIK_SEL_SWITCH, p, n) < 0 ? -1 : 0;
}

/* Reads command (sel, sub) into buf, which must hold 512 bytes.
 * Returns the number of bytes the camera sent, or -1. */
static int hik_get(uvc_device_handle_t *h, int sel, int sub, uint8_t *buf) {
  if (hik_switch(h, sel, sub)) return -1;
  memset(buf, 0, 512);
  int r = uvc_get_ctrl(h, HIK_XU, sel, buf, hik_len(h, sel), UVC_GET_CUR);
  return r < 0 ? -1 : r;
}

/* Writes command (sel, sub). data starts with the channel byte; it is zero-padded (or cut) to the
 * length the camera asks for. Waits up to half a second while the camera reports "busy".
 * Returns the camera's status byte (0 = accepted), or -1 if the USB transfer failed. */
static int hik_set(uvc_device_handle_t *h, int sel, int sub, const uint8_t *data, int dlen) {
  if (hik_switch(h, sel, sub)) return -1;
  int n = hik_len(h, sel);
  uint8_t buf[512] = {0};
  memcpy(buf, data, dlen < n ? dlen : n);
  if (uvc_set_ctrl(h, HIK_XU, sel, buf, n) < 0) return -1;
  int st = hik_status(h);
  for (int i = 0; st == 1 && i < 50; i++) { usleep(10000); st = hik_status(h); }   /* 1 = busy */
  return st;
}

/* ---- Thermometry settings: selector 3, sub-function 1 -------------------------------------------
 * An 81-byte record (the camera returns 80; the last byte is reserved). Byte offsets of the fields
 * Thermal Viewer changes; the other fields are written back unchanged. See docs/PROTOCOL.md for all. */
#define T_RANGE 0x06        /* temperature range: 2 = normal, 3 = high */
#define T_EMISSIVITY 0x10   /* u32, emissivity x 100 (0.95 -> 95) */
#define T_DIST_UNIT 0x14    /* distance unit: 2 = centimetres */
#define T_DISTANCE 0x15     /* u32, distance to the object */
#define T_AUTORANGE 0x44    /* 1 = switch range automatically */
#define T_ENV_ENABLE 0x4b   /* the app writes 2 */
#define T_ENV_TEMP 0x4c     /* u32, room (environment) temperature as (degC + 100) x 100 */

/* Reads the thermometry record into w (512 bytes). 0 on success. */
static int hik_get_therm(uvc_device_handle_t *h, uint8_t *w) { return hik_get(h, 3, 1, w) >= 80 ? 0 : -1; }
/* Writes the thermometry record back. Always read it first and change only the fields you mean to. */
static int hik_set_therm(uvc_device_handle_t *h, uint8_t *w) { w[0] = HIK_CHANNEL; return hik_set(h, 3, 1, w, HIK_THERM_LEN); }

/* ---- Contrast of the camera's picture: selector 2, sub-function 2, [channel, 0..100] ---------- */
static int hik_get_contrast(uvc_device_handle_t *h) { uint8_t b[512]; return hik_get(h, 2, 2, b) >= 2 ? b[1] : -1; }
static int hik_set_contrast(uvc_device_handle_t *h, int v) { uint8_t d[2] = { HIK_CHANNEL, (uint8_t)v }; return hik_set(h, 2, 2, d, 2); }

/* ---- Image enhancement: selector 2, sub-function 5, 25-byte record ------------------------------
 * The app only ever changes the detail (local contrast, "LSE") level; the other fields are noise
 * reduction, palette and similar, written back unchanged. */
#define E_PALETTE 5
#define E_LSE_ENABLED 6
#define E_LSE_LEVEL 7       /* detail level 0..100 */
static int hik_get_enh(uvc_device_handle_t *h, uint8_t *e) { return hik_get(h, 2, 5, e) >= HIK_ENH_LEN ? 0 : -1; }
static int hik_set_enh(uvc_device_handle_t *h, uint8_t *e) { e[0] = HIK_CHANNEL; return hik_set(h, 2, 5, e, HIK_ENH_LEN); }

/* ---- Shutter / flat-field correction: selector 2, sub-function 4, [channel] ---------------------
 * The camera closes its internal shutter for a moment and re-evens the picture (the click you hear). */
static int hik_shutter(uvc_device_handle_t *h) { uint8_t d[1] = { HIK_CHANNEL }; return hik_set(h, 2, 4, d, 1); }

/* ---- Device information: selector 1, sub-function 1 ---------------------------------------------
 * 488 bytes of fixed-size text fields (this reply has no channel byte). */
typedef struct { char firmware[65], hardware[65], type[65], protocol[5], serial[65], module_id[33], device_id[65]; } hik_device_info;

/* Copies a fixed-size, possibly unterminated text field, dropping leading spaces and non-printable bytes. */
static void hik_copy_text(char *dst, const uint8_t *src, int n) {
  int i = 0, j = 0;
  while (i < n && src[i] == ' ') i++;                      /* the module ID starts with a space */
  for (; i < n && src[i]; i++) if (src[i] >= 32 && src[i] < 127) dst[j++] = (char)src[i];
  dst[j] = 0;
}

static int hik_get_device_info(uvc_device_handle_t *h, hik_device_info *d) {
  uint8_t b[512];
  if (hik_get(h, 1, 1, b) < 0x1e4) return -1;
  hik_copy_text(d->firmware, b, 64); hik_copy_text(d->hardware, b + 0x80, 64); hik_copy_text(d->type, b + 0xc0, 64);
  hik_copy_text(d->protocol, b + 0x100, 4); hik_copy_text(d->serial, b + 0x104, 64);
  hik_copy_text(d->module_id, b + 0x184, 32); hik_copy_text(d->device_id, b + 0x1a4, 64);
  return 0;
}

/* ---- Product record: selector 23, sub-function 0x1D (read-only) ---------------------------------
 * Topdon's factory record as JSON text: {"guid", "model", "rn", "sn", "timestamp"}. "sn" is the serial
 * number on the camera's label (the device-info serial above is the HIKMICRO module's own).
 * First read: 5 bytes, total length = u32 at byte 1. Then chunked reads, each a 5-byte header
 * [02, sequence u32] followed by data; the assembled data is [u32 length][JSON text].
 * Writes up to cap-1 characters to out. 0 on success. */
static int hik_get_manage(uvc_device_handle_t *h, char *out, int cap) {
  uint8_t b[512];
  out[0] = 0;
  if (hik_switch(h, 23, 0x1d)) return -1;
  int r = uvc_get_ctrl(h, HIK_XU, 23, b, hik_len(h, 23), UVC_GET_CUR);
  if (r < 5) return -1;
  uint32_t total = hik_u32(b + 1), got = 0;
  if (total < 4 || total > 8192) return -1;
  uint8_t *all = (uint8_t *)calloc(1, total + 512);
  if (!all) return -1;
  for (int i = 0; i < 64 && got < total; i++) {
    r = uvc_get_ctrl(h, HIK_XU, 23, b, hik_len(h, 23), UVC_GET_CUR);
    if (r <= 5) break;
    memcpy(all + got, b + 5, r - 5); got += r - 5;
  }
  int j = 0;
  for (uint32_t i = 4; i < got && all[i] && j < cap - 1; i++) out[j++] = (char)all[i];
  out[j] = 0;
  free(all);
  return j > 0 ? 0 : -1;
}

/* Selector 4 holds the protocol tag. Everything above applies only when it reads "2.0";
 * returns 0 if so. Call this before any other command. */
static int hik_check_version(uvc_device_handle_t *h) {
  char v[8] = {0};
  uvc_get_ctrl(h, HIK_XU, 4, (uint8_t *)v, 4, UVC_GET_CUR);
  return strncmp(v, "2.0", 3) == 0 ? 0 : -1;
}
#endif
