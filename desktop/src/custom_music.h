/*****************************************************************************
**  THUG desktop -- custom soundtrack                                       **
**  desktop/src/custom_music.h                                              **
*****************************************************************************/

#ifndef THUG_CUSTOM_MUSIC_H
#define THUG_CUSTOM_MUSIC_H

#ifdef __cplusplus
extern "C" {
#endif

/* Decoder (custom_music_decode.c): one song at a time, 48 kHz s16 stereo. */
#ifdef _WIN32
#include <wchar.h>
int  cm_open( const wchar_t *path );
#else
int  cm_open( const char *path );
#endif
int  cm_read( short *out, int frames );		/* frames decoded, 0 at the end */
void cm_close( void );
int  cm_seek( unsigned int frame );	/* jump to a 48 kHz frame, 1 if done */

/* Soundtrack (custom_music.cpp). */

/* Index of a custom song from the engine's track name
   ("MUSIC\VAG\SONGS\THUGCUSTOM007" -> 7), or -1. */
int  custom_music_index( const char *track_name );
/* Opens custom song i in the decoder. */
int  custom_music_open( int i );

/* Called on every .qb before the engine parses it. Returns a patched copy
   (malloc'd, the caller frees it) or NULL to parse the original. */
unsigned char *custom_music_patch_qb( const char *file_name, const unsigned char *qb );

/* Playlist on/off by song title ("band: title"), kept in thug_playlist.txt
   (music.cpp asks these instead of trusting the save's bits by position). */
int  custom_music_playlist_known( void );	/* the file exists */
int  custom_music_playlist_off( const char *title );
void custom_music_playlist_set( const char *title, int off );

/* Bail vocal pitch (percent) of an extra skater by its profile name
   checksum (desktop_ped_N), 0 if it is not one or has no voice. */
int  custom_skater_voice_pitch( unsigned int name_checksum );

/* A random bail voice clip (Vita path of a WAV in data/voices) for that
   skater, never the same one twice running; 0 if it has no voice bank. */
int  custom_skater_voice_clip( unsigned int name_checksum, char *out, int out_size );

/* p_music.cpp: play the WAV at p_vita_path when the stream checksum is asked for. */
void desktop_voice_wav( unsigned int checksum, const char *p_vita_path );

#ifdef __cplusplus
}
#endif

#endif
