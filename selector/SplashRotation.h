/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef PIANO_SPLASH_ROTATION_H
#define PIANO_SPLASH_ROTATION_H
#include <stdint.h>

/* Physical order of the inherited ABL framebuffer, including the host tests. */
#define PANEL_W 3200U
#define PANEL_H 2136U

/* The low two bits are clockwise quarter turns. Bit 2 locks that orientation. */
unsigned PianoSplashRotation(const uint32_t *Frame, unsigned Preference);
#endif
