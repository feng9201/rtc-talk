// Copyright (c) 2026 rtc-rk-win contributors.
/** @file generate-h264-fixture.c
 *  @brief Explicit host-only H.264 fixture generator; not a client dependency.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <x264.h>
int main(int argc, char** argv) {
  if (argc != 2)
    return 1;
  x264_param_t p;
  if (x264_param_default_preset(&p, "ultrafast", "zerolatency") < 0)
    return 2;
  p.i_csp = X264_CSP_I420;
  p.i_width = 320;
  p.i_height = 240;
  p.i_threads = 1;
  p.i_fps_num = 1;
  p.i_fps_den = 1;
  p.b_vfr_input = 0;
  p.i_keyint_max = 1;
  p.i_bframe = 0;
  p.b_repeat_headers = 1;
  p.b_annexb = 1;
  p.b_aud = 1;
  if (x264_param_apply_profile(&p, "baseline") < 0)
    return 3;
  x264_t* encoder = x264_encoder_open(&p);
  if (!encoder)
    return 4;
  x264_picture_t input, output;
  if (x264_picture_alloc(&input, X264_CSP_I420, 320, 240) < 0)
    return 5;
  memset(input.img.plane[0], 41, 320 * 240);
  memset(input.img.plane[1], 240, 160 * 120);
  memset(input.img.plane[2], 110, 160 * 120);
  input.i_pts = 0;
  x264_nal_t* nals = 0;
  int count = 0;
  int bytes = x264_encoder_encode(encoder, &nals, &count, &input, &output);
  if (bytes <= 0)
    return 6;
  FILE* file = fopen(argv[1], "wb");
  if (!file)
    return 7;
  for (int i = 0; i < count; i++)
    if (fwrite(nals[i].p_payload, 1, nals[i].i_payload, file) !=
        (size_t)nals[i].i_payload)
      return 8;
  fclose(file);
  x264_picture_clean(&input);
  x264_encoder_close(encoder);
  return 0;
}
