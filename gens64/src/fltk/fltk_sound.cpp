// gens64: the sound output of gens-fltk through SDL3 (an audio stream on the default device). The core
// adds the samples of a frame into Seg_L/Seg_R (sound_core.h); after every frame Sound_Out_Frame takes
// them out as Write_Sound_Buffer of Gens.exe (G_dsound.cpp) does: master volume, Nitsuja's softening
// filter, stereo or mono, 16 bits. The stream keeps the queue; the emulation loop (fltk_main.cpp) waits
// until it holds less than a few frames, so the sound card sets the speed of the emulation.
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <SDL3/SDL.h>

#include "fltk_gui.h"
#include "sound_core.h"

int Sound_Stereo = 1;		// [Sound] Stereo
int Sound_Mute = 0;		// [Sound] Mute (24.12): the chips run, the frames go out as silence (the pace stays)
unsigned short MastVol = 128;	// [Sound] Master Volume (256 = 1.0)
// 28.12: [Sound] Latency: the frames of sound the emulation keeps queued (fltk_main.cpp; was 3, ~50 ms) and the
// device's buffer asked of SDL (1: 256 samples, 2: 512, 3: SDL's own): the sound nearer to the picture; less: clicks
// on a busy machine
int Sound_Latency = 2;

static SDL_AudioStream *stream;
static bool sdl_audio;		// SDL_INIT_AUDIO done
static int stream_rate, stream_channels;
static short out_buf[882 * 2];
static int out_bytes = 0;	// the last frame put out (Sound_Out_Repeat)

static inline int clamp16(int v) { return v < -0x8000 ? -0x8000 : v > 0x7FFF ? 0x7FFF : v; }

// gens64: no softening filter of Nitsuja (G_dsound.cpp; the menu item is gone, 20.12): it hid the
// aliasing of the old sound at the cost of the treble (-4.5 dB at 6 kHz, -15 dB at 10 kHz); the sound
// cores now are band-limited

bool Sound_Out_Open(void)
{
	Sound_Out_Close();
	if (Gui_Batch)
		return false;	// -batch: the chips run, nothing is played
	if (!sdl_audio)
	{
		SDL_SetAppMetadata("Gens64", NULL, "net.emu-land.gens64");
		// 28.12: the volume mixer's icon (Linux; fltk_about.cpp puts it in the icon theme)
		extern bool Gui_Desktop_Icon;
		if (Gui_Desktop_Icon)
			SDL_SetHint(SDL_HINT_AUDIO_DEVICE_APP_ICON_NAME, "gens64");
		// SDL would turn SIGINT / SIGTERM into its quit event, which nobody reads here: the program
		// could not be stopped from a terminal
		SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
		if (!SDL_InitSubSystem(SDL_INIT_AUDIO))
			return false;
		sdl_audio = true;
	}
	static const char *device_frames[4] = { NULL, "256", "512", NULL };
	int lat = Sound_Latency >= 1 && Sound_Latency <= 3 ? Sound_Latency : 2;
	if (device_frames[lat])
		SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, device_frames[lat]);
	else
		SDL_ResetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES);
	SDL_AudioSpec spec;
	spec.format = SDL_AUDIO_S16;
	spec.channels = Sound_Stereo ? 2 : 1;
	spec.freq = Sound_Rate;
	stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
	if (!stream)
		return false;
	stream_rate = spec.freq;
	stream_channels = spec.channels;
	SDL_ResumeAudioStreamDevice(stream);
	return true;
}

void Sound_Out_Close(void)
{
	if (stream)
		SDL_DestroyAudioStream(stream);	// closes its device too
	stream = NULL;
}

bool Sound_Out_Active(void) { return stream != NULL; }

const char *Sound_Out_Error(void) { return SDL_GetError(); }

void Sound_Out_Clear(void)
{
	out_bytes = 0;
	if (stream)
		SDL_ClearAudioStream(stream);
}

// the frames of sound in the queue (not yet taken by the device)
double Sound_Out_Queued_Frames(void)
{
	if (!stream || Seg_Length <= 0)
		return 0;
	int bytes = SDL_GetAudioStreamQueued(stream);
	return bytes / (double) (Seg_Length * stream_channels * 2);
}

// the samples of the frame in Seg_L/Seg_R as 16-bit PCM (Write_Sound_Buffer): master volume,
// stereo or mono (L + R) / 2; Seg_L/Seg_R are not changed. The number of samples.
int Sound_Frame_Pcm(short *out, int channels)
{
	int n = Seg_Length;
	if (n <= 0 || n > 882)
		return 0;
	static int L[882], R[882];
	for (int i = 0; i < n; i++)
	{
		L[i] = (Seg_L[i] * MastVol) >> 8;
		R[i] = (Seg_R[i] * MastVol) >> 8;
	}
	short *d = out;
	if (channels == 2)
	{
		for (int i = 0; i < n; i++)
		{
			*d++ = (short) clamp16(L[i]);
			*d++ = (short) clamp16(R[i]);
		}
	}
	else
	{
		// Write_Sound_Mono: (L + R) / 2, clamped before the halving
		for (int i = 0; i < n; i++)
		{
			int o = L[i] + R[i];
			*d++ = (short) (o < -0x10000 ? -0x8000 : o > 0xFFFF ? 0x7FFF : o >> 1);
		}
	}
	return n;
}

// the samples of the frame: out (play) or only cleared (fast forward, no output)
void Sound_Out_Frame(bool play)
{
	int n = Seg_Length;
	if (!play || !stream || stream_rate != Sound_Rate || n <= 0 || n > 882)
	{
		memset(Seg_L, 0, sizeof(int) * (n > 0 && n <= 882 ? n : 882));
		memset(Seg_R, 0, sizeof(int) * (n > 0 && n <= 882 ? n : 882));
		return;
	}
	n = Sound_Frame_Pcm(out_buf, stream_channels);
	if (Sound_Mute)
		memset(out_buf, 0, sizeof(short) * n * stream_channels);	// the WAV dump and the video took the sound before
	memset(Seg_L, 0, sizeof(int) * Seg_Length);
	memset(Seg_R, 0, sizeof(int) * Seg_Length);
	out_bytes = n * stream_channels * (int) sizeof(short);
	SDL_PutAudioStreamData(stream, out_buf, out_bytes);
	// tests (24.12): GENS64_SOUND_DUMP=<file> — what goes to the speakers, raw 16-bit at the stream's rate
	static FILE *dump = getenv("GENS64_SOUND_DUMP") ? fopen(getenv("GENS64_SOUND_DUMP"), "wb") : NULL;
	if (dump)
		fwrite(out_buf, 1, out_bytes, dump), fflush(dump);
}

// Slow Mode: the sound of the last frame again for the frames not emulated (as Write_Sound_Buffer of
// Gens.exe, which repeated the last segment)
void Sound_Out_Repeat(void)
{
	if (stream && out_bytes > 0)
		SDL_PutAudioStreamData(stream, out_buf, out_bytes);
}
