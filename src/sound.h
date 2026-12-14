/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef JABO_SOUND_H
#define JABO_SOUND_H

/* Starts playing a sound file and returns immediately. A NULL file means the
 * built-in capture sound. Failures are silent: a missing sound is never a
 * reason to lose a screenshot. */
void sound_play(const char *file);

#endif
