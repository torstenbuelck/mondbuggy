// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Torsten Bülck und Claude
//
// ay2wav – AY-Protokoll aus dem Emulator-Mitschnitt in eine WAV-Datei umsetzen.
//
//   ay2wav EINGABE.ay AUSGABE.wav
//
// Eingabe (NKCEMU_CAPTURE, siehe tools/video.sh): Paare (Register 0..13, Wert),
// 0xFF markiert eine Seitenumschaltung = ein Bild = 1/50 s. Ausgabe: 44100 Hz mono
// 16 Bit, genau 882 Samples je Bild – damit passt der Ton bildgenau zum Video.
// Klang über Ayumi wie im Emulator (AY-3-8910 mit 2 MHz), wird mit dessen
// ayumi.c übersetzt.

#include <stdio.h>
#include <stdint.h>
#include "ayumi.h"

#define RATE    44100
#define PER_FRM (RATE / 50)
#define VOLUME  0.6

static struct ayumi ay;
static int reg[14];

// Töne, Mischer, Lautstärken und Rauschen aus den Registern übernehmen
static void apply(void)
{
	int mix = reg[7];
	for (int c = 0; c < 3; c++) {
		ayumi_set_tone(&ay, c, reg[2 * c] | ((reg[2 * c + 1] & 0x0F) << 8));
		ayumi_set_mixer(&ay, c, (mix >> c) & 1, (mix >> (c + 3)) & 1, (reg[8 + c] >> 4) & 1);
		ayumi_set_volume(&ay, c, reg[8 + c] & 0x0F);
	}
	ayumi_set_noise(&ay, reg[6] & 0x1F);
}

static void put16(FILE *f, unsigned v) { fputc(v & 0xFF, f); fputc(v >> 8, f); }
static void put32(FILE *f, uint32_t v) { put16(f, v & 0xFFFF); put16(f, v >> 16); }

static void header(FILE *f, uint32_t samples)
{
	fwrite("RIFF", 1, 4, f); put32(f, 36 + 2 * samples);
	fwrite("WAVEfmt ", 1, 8, f); put32(f, 16);
	put16(f, 1); put16(f, 1); put32(f, RATE); put32(f, 2 * RATE); put16(f, 2); put16(f, 16);
	fwrite("data", 1, 4, f); put32(f, 2 * samples);
}

int main(int argc, char **argv)
{
	if (argc != 3) {
		fprintf(stderr, "Aufruf: ay2wav EINGABE.ay AUSGABE.wav\n");
		return 1;
	}
	FILE *in = fopen(argv[1], "rb"), *out = fopen(argv[2], "wb");
	if (!in || !out) {
		perror("ay2wav");
		return 1;
	}
	header(out, 0);
	reg[7] = 0xFF;                       // alles aus wie nach dem Reset
	ayumi_configure(&ay, 0, 2000000, RATE);
	for (int c = 0; c < 3; c++)
		ayumi_set_pan(&ay, c, 0.5, 0);
	apply();

	uint32_t samples = 0;
	int ch;
	while ((ch = fgetc(in)) != EOF) {
		if (ch == 0xFF) {
			for (int i = 0; i < PER_FRM; i++) {
				ayumi_process(&ay);
				ayumi_remove_dc(&ay);
				double v = ay.left * VOLUME;
				v = v > 1 ? 1 : v < -1 ? -1 : v;
				put16(out, (uint16_t)(int16_t)(v * 32767));
			}
			samples += PER_FRM;
			continue;
		}
		int v = fgetc(in);
		if (v == EOF || ch > 13)
			break;
		reg[ch] = v;
		if (ch == 11 || ch == 12)
			ayumi_set_envelope(&ay, reg[11] | (reg[12] << 8));
		else if (ch == 13)
			ayumi_set_envelope_shape(&ay, v & 0x0F);   // startet die Hüllkurve neu
		else
			apply();
	}
	fseek(out, 0, SEEK_SET);
	header(out, samples);
	fclose(out);
	fprintf(stderr, "ay2wav: %u Bilder\n", samples / PER_FRM);
	return 0;
}
