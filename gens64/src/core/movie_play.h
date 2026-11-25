// gens64: starting the playback of a movie (movie_play.cpp, core)
#ifndef GENS64_MOVIE_PLAY_H
#define GENS64_MOVIE_PLAY_H

#include "movie.h"

extern typeMovie SubMovie;	// the movie chosen in the dialog or by name, before it plays
extern int PlayMovieCanceled;

const char* PathWithoutPrefixDotOrSlash(const char* path);	// skips leading ".\", "/", spaces
int LoadSubMovie(char* filename);	// GetMovieInfo into SubMovie; the name is made absolute (Gens_Path)
void PlaySubMovie();			// SubMovie -> MainMovie, controllers from the movie
void PutSubMovieErrorInStr_Tmp(int gmiRV, const char* filename, char* header);
void BeginMoviePlayback();		// opens MainMovie, loads its state or resets the system
const char* Core_Play_Movie(const char* filename);	// all of the above for a GMV file; NULL = playing

#endif
