// Not part of upstream chiaki-ng. Added in the chiaki-ng-control-pipe fork on 2026-12-14.
// The picture controls of the control pipe, version 4: what the four numbers mean is written in
// docs/control-pipe.md. One pass on the finished picture, at the size of the window, before the dither.
//
// The sharpening is RCAS from AMD's FidelityFX FSR 1.0.2 (as FSR.glsl next to this file), run here on the
// picture's brightness, so that edges never change their colour:
//
// Copyright (c) 2021 Advanced Micro Devices, Inc. All rights reserved.
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
// THE SOFTWARE.

//!PARAM pipe_sharpness
//!DESC Sharpness, 0 to 1
//!TYPE DYNAMIC float
//!MINIMUM 0.0
//!MAXIMUM 1.0
0.0

//!PARAM pipe_contrast
//!DESC Contrast, -1 to 1
//!TYPE DYNAMIC float
//!MINIMUM -1.0
//!MAXIMUM 1.0
0.0

//!PARAM pipe_colour
//!DESC Colour, -1 to 1
//!TYPE DYNAMIC float
//!MINIMUM -1.0
//!MAXIMUM 1.0
0.0

//!PARAM pipe_brightness
//!DESC Brightness, -1 to 1
//!TYPE DYNAMIC float
//!MINIMUM -1.0
//!MAXIMUM 1.0
0.0

//!HOOK OUTPUT
//!BIND HOOKED
//!DESC Control pipe: picture controls

#define RCAS_LIMIT 0.1875   // 1/4 - 1/16, AMD's limit: past it edges look unnatural

const vec3 LUMA = vec3(0.2126, 0.7152, 0.0722);

float ring(vec2 off) {
	return dot(clamp(HOOKED_texOff(off).rgb, 0.0, 1.0), LUMA);
}

vec4 hook() {
	vec4 pix = HOOKED_tex(HOOKED_pos);
	vec3 rgb = clamp(pix.rgb, 0.0, 1.0);

	if (pipe_sharpness > 0.0) {
		float e = dot(rgb, LUMA);
		float n = ring(vec2(0.0, -1.0));
		float s = ring(vec2(0.0, 1.0));
		float w = ring(vec2(-1.0, 0.0));
		float o = ring(vec2(1.0, 0.0));
		float lo = min(min(n, s), min(w, o));
		float hi = max(max(n, s), max(w, o));
		// as much as keeps the result between black and white, and never more than the limit
		float to_black = min(lo, e) / max(4.0 * hi, 1e-5);
		float to_white = (1.0 - max(hi, e)) / min(4.0 * lo - 4.0, -1e-5);
		float lobe = clamp(max(-to_black, to_white), -RCAS_LIMIT, 0.0) * pipe_sharpness;
		// less on noise: a stream's blocks and grain are not edges
		float range = max(hi, e) - min(lo, e);
		float noise = range > 0.0 ? clamp(abs(0.25 * (n + s + w + o) - e) / range, 0.0, 1.0) : 0.0;
		lobe *= 1.0 - 0.5 * noise;
		float sharp = (lobe * (n + s + w + o) + e) / (4.0 * lobe + 1.0);
		rgb = clamp(rgb + (sharp - e), 0.0, 1.0);
	}

	// black stays black and white stays white in both curves
	rgb = mix(rgb, smoothstep(0.0, 1.0, rgb), 0.7 * pipe_contrast);
	rgb = pow(rgb, vec3(exp2(-0.6 * pipe_brightness)));

	float grey = dot(rgb, LUMA);
	float room = 1.0;
	if (pipe_colour > 0.0)      // what is already strong gets less, so nothing turns into a flat patch
		room -= max(rgb.r, max(rgb.g, rgb.b)) - min(rgb.r, min(rgb.g, rgb.b));
	rgb = clamp(grey + (rgb - grey) * (1.0 + 0.8 * pipe_colour * room), 0.0, 1.0);

	return vec4(rgb, pix.a);
}
