realesr-general-x4v3.onnx
  Real-ESRGAN "general x4 v3" (SRVGGNetCompact, 1.2M parameters), 4x super-resolution.
  Weights by Xintao Wang et al., https://github.com/xinntao/Real-ESRGAN, BSD-3-Clause licence.
  ONNX export from https://huggingface.co/jonathanst29/tinier-upscale-models (BSD-3-Clause).
  SHA-256 924ebad6532777303582d4ce7811849b88869231a3ae7093e0f21200249df8d5
  Input float32 [1,3,h,w] RGB 0..1, output [1,3,4h,4w].
Used by Thermal Viewer's TISR option, the counterpart of TopInfrared's TISR "High" (an ESRGAN model run on the phone).
