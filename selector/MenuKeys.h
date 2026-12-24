/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef PIANO_MENU_KEYS_H
#define PIANO_MENU_KEYS_H
#include "EarlyKeys.h"
#include "EarlyPogo.h"

enum { CHORD_IDLE, CHORD_HELD, CHORD_CONSUMED };

typedef struct {
  uint64_t Next;
  uint8_t Single;
  uint8_t Repeating;
  uint8_t Chord;
} PIANO_MENU_KEYS;

/* Called with debounced samples. A short chord pauses on release, a one-second
 * hold changes language exactly once. Wait for both keys up before rearming. */
static inline unsigned PianoMenuVolumeEvent(PIANO_MENU_KEYS *State, uint8_t Previous,
                                            uint8_t Keys, uint64_t Now, uint64_t Freq) {
  const uint8_t Both = PIANO_EARLY_KEY_UP | PIANO_EARLY_KEY_DOWN;
  uint8_t Vol = Keys & Both;
  if (Keys & PIANO_EARLY_KEY_POWER) {
    State->Single = 0;
    State->Chord = Vol ? CHORD_CONSUMED : CHORD_IDLE;
    return PIANO_POGO_EV_NONE;
  }
  if (Vol == Both) {
    State->Single = 0;
    if (!State->Chord) {
      State->Chord = CHORD_HELD;
      State->Next = Now + Freq;
    } else if (State->Chord == CHORD_HELD && Now >= State->Next) {
      State->Chord = CHORD_CONSUMED;
      return PIANO_POGO_EV_LANGUAGE;
    }
  } else if (State->Chord) {
    unsigned Action = PIANO_POGO_EV_NONE;
    if (State->Chord == CHORD_HELD)
      Action = Now >= State->Next ? PIANO_POGO_EV_LANGUAGE : PIANO_POGO_EV_PAUSE;
    State->Chord = Vol ? CHORD_CONSUMED : CHORD_IDLE;
    return Action;
  } else {
    /* Give the second finger 80 ms to join without moving the selection. */
    if (Vol && Vol != (Previous & Both)) {
      State->Single = Vol;
      State->Repeating = 0;
      State->Next = Now + Freq * 80 / 1000;
    }
    if (State->Single && (!Vol || Now >= State->Next)) {
      uint8_t Key = State->Single;
      State->Single = Vol;
      if (!Vol && State->Repeating) return PIANO_POGO_EV_NONE;
      State->Next = Now + Freq * (State->Repeating ? 170 : 300) / 1000;
      State->Repeating = 1;
      return Key == PIANO_EARLY_KEY_UP ? PIANO_POGO_EV_PREV : PIANO_POGO_EV_NEXT;
    }
  }
  return PIANO_POGO_EV_NONE;
}
#endif
