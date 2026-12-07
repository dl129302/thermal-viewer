# Topdon TC001 Mini: USB protocol notes

How Thermal Viewer talks to the camera. The camera is a Topdon TC001 Mini built on a HIKMICRO thermal
module; on USB it is `2BDF:0102`, a standard USB Video Class (UVC 1.1) camera.

These notes were worked out, for interoperability, from how the TopInfrared Android app (version 6.00.005)
communicates with the camera, and every command below was then confirmed on a real camera. No code from
the app is used in Thermal Viewer.

## Video

Thermal Viewer uses the YUYV format the camera describes as **8642 x 8 at 25 fps**. Each frame is
138,272 bytes and is really a container:

| Bytes | Contents |
|---|---|
| 0 – 4639 | Header: magic `73 77 82 70`, header size 4636, image 96 x 96, data size 18432, frame rate 25, a timestamp |
| 4640 – 23071 | 96 x 96 temperature codes, 16-bit little-endian, row by row |
| last 115,200 | The camera's own processed picture, 240 x 240 YUYV. U and V are always 128 (grey, white hot) |

**Temperature:** °C = code / 64 − 50.15. (The app adds 14272 and treats the result as Kelvin × 64.)
Emissivity, distance and room temperature are applied inside the camera, so they change the codes.

The 240 x 240 picture is what the app colours and shows; contrast and detail settings affect only it.

## Settings: the extension unit

Extension unit 10, GUID `{a29e7641-de04-47e3-8b2b-f4341aff003b}`, on interface 0. HIKMICRO calls this
"protocol V2.0". Selector 4 holds the version tag; it must read `"2.0"`.

| Selector | Use |
|---|---|
| 1, 2, 3, 23 | Data selectors: the selector number is the command group |
| 4 | Version tag `"2.0"` |
| 5 | Command switch: `[selector, sub-function]` (2 bytes on this camera) |
| 6 | Status of the last write: 0 ok, 1 busy, 4 out of range, 7 invalid request, 9 unsupported sub-function |
| 16 | Firmware upgrade — **never used** |

### Reading a command
1. `SET_CUR` selector 5 = `[selector, sub]`
2. `GET_LEN` selector → n
3. `GET_CUR` selector, n bytes. Byte 0 is the channel (1); fields follow.

### Writing a command
1. `SET_CUR` selector 5 = `[selector, sub]`
2. `GET_LEN` selector → n
3. `SET_CUR` selector = `[01, data…]`, zero-padded to n
4. Poll `GET_CUR` selector 6 until it is not 1 (busy). 0 = accepted.

Multi-byte values are little-endian. Records are always read first, changed, and written back whole.

## Commands used

| Command | Selector / sub | Data |
|---|---|---|
| Device information (read) | 1 / 1 | 488 bytes of text fields, no channel byte: firmware @0x00, hardware @0x80, device type @0xC0, protocol @0x100, module serial @0x104, module ID @0x184, device ID @0x1A4 |
| Contrast | 2 / 2 | `[ch, 0..100]` |
| Shutter (flat-field correction) | 2 / 4 | `[ch]` |
| Image enhancement | 2 / 5 | 25 bytes, below |
| Thermometry settings | 3 / 1 | 81 bytes (the camera returns 80), below |
| Product record (read) | 23 / 0x1D | JSON, below |

Commands that exist but Thermal Viewer never sends: firmware upgrade (selector 16), expert/factory
calibration (3 / 0x10, 3 / 0x11), raw serial passthrough (1 / 0x18).

### Thermometry record (selector 3, sub 1)

| Offset | Size | Field |
|---|---|---|
| 0x00 | 1 | channel |
| 0x01 | 1 | enabled |
| 0x02–0x04 | 1 each | show max / min / average |
| 0x05 | 1 | unit (1 = °C) |
| 0x06 | 1 | range: 2 normal, 3 high |
| 0x07 | 1 | calibration coefficient enabled |
| 0x08 | 4 | calibration coefficient |
| 0x0C | 4 | optics window temperature, (°C + 100) × 10 |
| 0x10 | 4 | **emissivity × 100** |
| 0x14 | 1 | **distance unit, 2 = cm** |
| 0x15 | 4 | **distance** |
| 0x19 | 1 | reflective temperature enabled |
| 0x1A | 4 | reflective temperature, (°C + 100) × 10 |
| 0x1E | 1 | info display position |
| 0x1F | 1 | stream overlay |
| 0x20 | 4 | alert, (°C + 100) × 10 |
| 0x24 | 4 | alarm, (°C + 100) × 10 |
| 0x28 | 4 | optics transmittance × 100 |
| 0x2C–0x33 | 1 each | centre temperature, background colour, alarm colour, alarm type, alarm rule, auto drift, SSE compensation, raw data |
| 0x34–0x43 | 4 each | range upper / lower / excursion upper / excursion lower limits |
| 0x44 | 1 | **automatic range, 1 = on** |
| 0x45 | 4 | humidity × 10 |
| 0x49 | 1 | float transmission mode |
| 0x4A | 1 | shift length |
| 0x4B | 1 | **environment temperature enable (the app writes 2)** |
| 0x4C | 4 | **environment (room) temperature, (°C + 100) × 100** |
| 0x50 | 1 | reserved (not returned by the camera) |

Fields in bold are the ones Thermal Viewer changes.

### Image enhancement record (selector 2, sub 5)

0 channel, 1 noise-reduction mode, 2 general level, 3 frame noise reduction, 4 inter-frame noise reduction,
5 palette, 6 detail (LSE) enabled, **7 detail level**, 8 wide-temperature mode, 9 u32 wide-temperature upper
threshold, 0x0D u32 lower threshold, 0x11 bird-watching mode, 0x12 highlight mode, 0x13 highlight level,
0x14 edge mode, 0x15 edge level, 0x16 wide-temperature work, 0x17 ISP AGC mode, 0x18 AI super-resolution.
The app only changes the detail level.

### Product record (selector 23, sub 0x1D)

1. `GET_CUR` → 5 bytes; total length is the u32 at byte 1.
2. Repeated `GET_CUR` → each reply is a 5-byte header `[02, sequence u32]` followed by data.
3. The assembled data is `[u32 length][JSON]`, for example
   `{"guid": "...", "model": "TC001 Mini", "rn": "...", "sn": "...", "timestamp": "..."}`.
   `sn` is the serial number printed on the camera.

## The app's TISR

TopInfrared's TISR (Thermal Image Super-Resolution) is done entirely on the phone: Medium is a 2× upscaling
filter, High a 4× ESRGAN neural network. Nothing is sent to the camera. Thermal Viewer's TISR uses the
open Real-ESRGAN general x4 v3 model instead.
