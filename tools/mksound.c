/* SPDX-License-Identifier: GPL-3.0-or-later */

/* Writes jabo's capture sound: a shutter click that rings out as a small,
 * slightly sour bell. It is synthesised at build time so the repository
 * carries no binary audio.
 *
 * Usage: mksound OUTPUT.wav */

#define _GNU_SOURCE
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define RATE 48000
#define SECONDS 0.85
#define PEAK 0.42

struct partial {
	double ratio; /* frequency relative to the strike note */
	double gain;
	double decay; /* seconds to fall to 1/e */
};

/* The partials of a church bell: a hum an octave below the strike note, and
 * above it the minor third that makes bells sound mournful. */
static const struct partial bell[] = {
	{ 0.50, 0.45, 0.42 },
	{ 1.00, 1.00, 0.30 },
	{ 1.19, 0.62, 0.24 },
	{ 1.50, 0.34, 0.17 },
	{ 2.00, 0.48, 0.13 },
	{ 2.51, 0.22, 0.09 },
	{ 3.01, 0.16, 0.07 },
	{ 4.17, 0.09, 0.045 },
};

static uint32_t noise_state = 0x6a61626f;

static double noise(void) {
	noise_state = noise_state * 1664525u + 1013904223u;
	return (double)(noise_state >> 8) / (double)(1 << 23) - 1.0;
}

static void put16(FILE *fp, unsigned v) {
	fputc(v & 0xff, fp);
	fputc((v >> 8) & 0xff, fp);
}

static void put32(FILE *fp, unsigned long v) {
	put16(fp, v & 0xffff);
	put16(fp, (v >> 16) & 0xffff);
}

int main(int argc, char **argv) {
	if (argc != 2) {
		fprintf(stderr, "usage: %s OUTPUT.wav\n", argv[0]);
		return 1;
	}

	const int frames = (int)(RATE * SECONDS);
	const double strike = 311.13; /* E flat */
	const int count = (int)(sizeof(bell) / sizeof(bell[0]));
	double *left = calloc((size_t)frames, sizeof(double));
	double *right = calloc((size_t)frames, sizeof(double));

	if (!left || !right) {
		return 1;
	}

	double last_noise = 0.0, peak = 0.0;

	for (int i = 0; i < frames; i++) {
		double t = (double)i / RATE;
		double l = 0.0, r = 0.0;

		/* The bell. The right ear hears it a hair sharp, which makes the
		 * tone shimmer instead of sitting dead centre. */
		for (int p = 0; p < count; p++) {
			double env = bell[p].gain * exp(-t / bell[p].decay);
			double f = strike * bell[p].ratio;

			l += env * sin(2.0 * M_PI * f * t);
			r += env * sin(2.0 * M_PI * f * 1.0017 * t + 0.4 * p);
		}

		/* The shutter: two short bursts of bright noise, 45 ms apart. */
		double n = noise();
		double bright = n - last_noise;
		last_noise = n;

		double click = 0.9 * exp(-t / 0.0035);

		if (t > 0.045) {
			click += 0.5 * exp(-(t - 0.045) / 0.005);
		}

		l += click * bright;
		r += click * bright;

		/* No clicks from hard edges: ease in over 2 ms, out over 90 ms. */
		double fade = 1.0;

		if (t < 0.002) {
			fade = t / 0.002;
		}

		if (t > SECONDS - 0.09) {
			fade = (SECONDS - t) / 0.09;
		}

		left[i] = l * fade;
		right[i] = r * fade;

		if (fabs(left[i]) > peak) {
			peak = fabs(left[i]);
		}

		if (fabs(right[i]) > peak) {
			peak = fabs(right[i]);
		}
	}

	FILE *fp = fopen(argv[1], "wb");

	if (!fp) {
		perror(argv[1]);
		return 1;
	}

	unsigned long bytes = (unsigned long)frames * 4;

	fwrite("RIFF", 1, 4, fp);
	put32(fp, 36 + bytes);
	fwrite("WAVEfmt ", 1, 8, fp);
	put32(fp, 16);
	put16(fp, 1); /* PCM */
	put16(fp, 2); /* stereo */
	put32(fp, RATE);
	put32(fp, RATE * 4);
	put16(fp, 4);
	put16(fp, 16);
	fwrite("data", 1, 4, fp);
	put32(fp, bytes);

	double gain = peak > 0.0 ? PEAK / peak : 0.0;

	for (int i = 0; i < frames; i++) {
		put16(fp, (unsigned)(int16_t)lrint(left[i] * gain * 32767.0));
		put16(fp, (unsigned)(int16_t)lrint(right[i] * gain * 32767.0));
	}

	free(left);
	free(right);
	return fclose(fp) == 0 ? 0 : 1;
}
