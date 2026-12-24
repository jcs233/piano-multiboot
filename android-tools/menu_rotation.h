/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef PIANO_MENU_ROTATION_H
#define PIANO_MENU_ROTATION_H
#include <string.h>
#include "../selector/BootRequest.h"

/* auto:N is a snapshot from Android, N alone locks the chosen angle. */
static const char menu_rotations[8][9] = {
  "auto:0", "auto:90", "auto:180", "auto:270", "0", "90", "180", "270"
};

static int parse_menu_rotation(const char *arg) {
  for (int i = 0; i < 8; ++i) if (!strcmp(arg, menu_rotations[i])) return i;
  return -1;
}

static const char *menu_rotation_name(uint32_t settings) {
  return menu_rotations[(settings & PIANO_BOOT_ROTATION_MASK) >> PIANO_BOOT_ROTATION_SHIFT];
}

static uint32_t with_menu_rotation(uint32_t settings, int rotation) {
  if (rotation < 0) return settings;
  return (settings & ~PIANO_BOOT_ROTATION_MASK) | ((uint32_t)rotation << PIANO_BOOT_ROTATION_SHIFT);
}
#endif
