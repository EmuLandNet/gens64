// gens64: the sound output of gens-fltk through SDL3 (an audio stream on the default device). The core
// adds the samples of a frame into Seg_L/Seg_R (sound_core.h); after every frame Sound_Out_Frame takes
// them out as Write_Sound_Buffer of Gens.exe (G_dsound.cpp) does: master volume, Nitsuja's softening
// filter, stereo or mono, 16 bits. The stream keeps the queue; the emulation loop (fltk_main.cpp) waits
// until it holds less than a few frames, so the sound card sets the speed of the emulation.
#include <string.h>
#include <SDL3/SDL.h>

#include "fltk_gui.h"
#include "sound_core.h"

int Sound_Stereo = 1;		// [Sound] Stereo
int Sound_Soften = 0;		// [Sound] SoundSoftenFilter
unsigned short MastVol = 128;	// [Sound] Master Volume (256 = 1.0)

static SDL_AudioStream *stream;
static bool sdl_audio;		// SDL_INIT_AUDIO done
static int stream_rate, stream_channels;
static short out_buf[882 * 2];
static int out_bytes = 0;	// the last frame put out (Sound_Out_Repeat)

static inline int clamp16(int v) { return v < -0x8000 ? -0x8000 : v > 0x7FFF ? 0x7FFF : v; }

// Nitsuja's sound softening filter (G_dsound.cpp)
static int lowpass(const int *buf, int i, int len)
{
	return (3 * buf[i]
		+ 2 * buf[i + 1 < len ? i + 1 : len - 1] + 2 * buf[i - 1 > 0 ? i - 1 : 0]
		+ 1 * buf[i + 2 < len ? i + 2 : len - 1] + 1 * buf[i - 2 > 0 ? i - 2 : 0]) / 9;
}

bool Sound_Out_Open(void)
{
	Sound_Out_Close();
	if (Gui_Batch)
		return false;	// -batch: the chips run, nothing is played
	if (!sdl_audio)
	{
		SDL_SetAppMetadata("Gens64", NULL, "net.emu-land.gens64");
		// SDL would turn SIGINT / SIGTERM into its quit event, which nobody reads here: the program
		// could not be stopped from a terminal
		SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
		if (!SDL_InitSubSystem(SDL_INIT_AUDIO))
			return false;
		sdl_audio = true;
	}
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
	for (int i = 0; i < n; i++)
	{
		Seg_L[i] = (Seg_L[i] * MastVol) >> 8;
		Seg_R[i] = (Seg_R[i] * MastVol) >> 8;
	}
	short *d = out_buf;
	if (stream_channels == 2)
	{
		for (int i = 0; i < n; i++)
		{
			*d++ = (short) clamp16(Sound_Soften ? lowpass(Seg_L, i, n) : Seg_L[i]);
			*d++ = (short) clamp16(Sound_Soften ? lowpass(Seg_R, i, n) : Seg_R[i]);
		}
	}
	else
	{
		// Write_Sound_Mono: (L + R) / 2, clamped before the halving
		for (int i = 0; i < n; i++)
		{
			int out = Sound_Soften ? lowpass(Seg_L, i, n) + lowpass(Seg_R, i, n) : Seg_L[i] + Seg_R[i];
			*d++ = (short) (out < -0x10000 ? -0x8000 : out > 0xFFFF ? 0x7FFF : out >> 1);
		}
	}
	memset(Seg_L, 0, sizeof(int) * n);
	memset(Seg_R, 0, sizeof(int) * n);
	out_bytes = (int) ((d - out_buf) * sizeof(short));
	SDL_PutAudioStreamData(stream, out_buf, out_bytes);
}

// Slow Mode: the sound of the last frame again for the frames not emulated (as Write_Sound_Buffer of
// Gens.exe, which repeated the last segment)
void Sound_Out_Repeat(void)
{
	if (stream && out_bytes > 0)
		SDL_PutAudioStreamData(stream, out_buf, out_bytes);
}
