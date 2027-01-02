/*****************************************************************************
**  THUG desktop -- custom soundtrack                                       **
**  desktop/src/custom_music.cpp                                            **
**                                                                          **
**  Songs dropped in "custom_music" next to thug.exe (MP3, OGG, FLAC, WAV, **
**  subfolders too) join the game's own playlist:                          **
**                                                                          **
**  - Their names come from the files' tags: album artist (artist when     **
**    there is none) and title; "Artist - Title" file names otherwise.     **
**  - Their genre tag puts them under the menu's Punk, Hip Hop or          **
**    Rock/Other heading (anything else is Other, like the game's own).    **
**  - The game's playlist lives in its scripts: the playlist_tracks array  **
**    (band, track_title, genre, path) feeds LoadPermSongs, the playlist   **
**    menu, shuffle and the now-playing text. The songs are appended to    **
**    that array while the .qb loads, so every one of those works on them  **
**    unchanged.                                                           **
**  - The engine saves the playlist as 128 on/off bits: the game's own     **
**    songs plus at most as many custom songs as fit in 128.               **
**                                                                          **
**  The patch works on script tokens (Gel/Scripting/tokens.h).            **
*****************************************************************************/

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdint.h>
#include <string>
#include <vector>
#include <algorithm>

#include "custom_music.h"
#include "vita_log.h"

extern "C" void desktop_host_path( const char *vita_path, char *out, size_t out_size );

namespace
{

#ifdef _WIN32
typedef std::wstring Chemin;
#else
typedef std::string Chemin;
#endif

struct Piste
{
	Chemin      chemin;
	std::string cle;		// relative path, lower case: the order
	std::string bande;		// album artist (or artist)
	std::string titre;
	int         genre;		// playlist genre: 0 punk, 1 hip hop, 2 rock/other
};

static std::vector<Piste> s_pistes;			// every file found
static int  s_nb_actives = -1;				// how many joined playlist_tracks
static bool s_scanne = false;

const int MAX_PISTES_JEU = 512;				// MAX_NUM_TRACKS (Gel/Music/music.h)
const int GENRE_AUTRE = 2;		// the menu's Rock/Other

// --- text --------------------------------------------------------------------

// UTF-8 -> what the game's fonts draw: printable ASCII. Accented Latin
// letters lose their accent, typographic quotes and dashes become plain
// ones, anything else becomes nothing. Backslashes go too: in game text
// they start button icons ("\b7").
static std::string vers_jeu( const std::string &u )
{
	static const char *latin =	// U+00C0 - U+00FF
		"AAAAAAACEEEEIIII" "DNOOOOOxOUUUUYTs" "aaaaaaaceeeeiiii" "dnooooo/ouuuuyty";
	std::string o;
	for( size_t i = 0; i < u.size(); )
	{
		unsigned c = (unsigned char)u[i];
		unsigned cp; int n;
		if( c < 0x80 )			{ cp = c; n = 1; }
		else if(( c >> 5 ) == 6 )	{ cp = c & 0x1f; n = 2; }
		else if(( c >> 4 ) == 14 )	{ cp = c & 0x0f; n = 3; }
		else if(( c >> 3 ) == 30 )	{ cp = c & 0x07; n = 4; }
		else					{ ++i; continue; }
		if( i + n > u.size()) break;
		for( int k = 1; k < n; ++k )
			cp = ( cp << 6 ) | ((unsigned char)u[i + k] & 0x3f );
		i += n;
		if( cp >= 0x20 && cp < 0x7f && cp != '\\' )	o += (char)cp;
		else if( cp == '\t' )						o += ' ';
		else if( cp >= 0xc0 && cp <= 0xff )			o += latin[cp - 0xc0];
		else if( cp == 0x2018 || cp == 0x2019 || cp == 0xb4 )	o += '\'';
		else if( cp == 0x201c || cp == 0x201d )		o += '\'';
		else if( cp == 0x2013 || cp == 0x2014 )		o += '-';
		else if( cp == 0x2026 )						o += "...";
		else if( cp == 0xdf )						o += "ss";
	}
	// Trim, squeeze spaces.
	std::string r;
	for( size_t i = 0; i < o.size(); ++i )
		if( o[i] != ' ' || ( !r.empty() && r[r.size() - 1] != ' ' ))
			r += o[i];
	while( !r.empty() && r[r.size() - 1] == ' ' )
		r.erase( r.size() - 1 );
	return r;
}

// Shortens to at most n characters, at a word break, with "...".
static void coupe( std::string &s, int n )
{
	if((int)s.size() <= n ) return;
	s = s.substr( 0, n - 3 );
	size_t esp = s.rfind( ' ' );
	if( esp != std::string::npos && esp > s.size() / 2 ) s = s.substr( 0, esp );
	while( !s.empty() && ( s[s.size() - 1] == ' ' || s[s.size() - 1] == ',' || s[s.size() - 1] == '-' )) s.erase( s.size() - 1 );
	s += "...";
}

static std::string latin1_vers_utf8( const unsigned char *p, size_t n )
{
	std::string o;
	for( size_t i = 0; i < n && p[i]; ++i )
	{
		if( p[i] < 0x80 ) o += (char)p[i];
		else { o += (char)( 0xc0 | ( p[i] >> 6 )); o += (char)( 0x80 | ( p[i] & 0x3f )); }
	}
	return o;
}

static void ajoute_utf8( std::string &o, unsigned cp )
{
	if( cp < 0x80 ) o += (char)cp;
	else if( cp < 0x800 ) { o += (char)( 0xc0 | ( cp >> 6 )); o += (char)( 0x80 | ( cp & 0x3f )); }
	else if( cp < 0x10000 ) { o += (char)( 0xe0 | ( cp >> 12 )); o += (char)( 0x80 | (( cp >> 6 ) & 0x3f )); o += (char)( 0x80 | ( cp & 0x3f )); }
	else { o += (char)( 0xf0 | ( cp >> 18 )); o += (char)( 0x80 | (( cp >> 12 ) & 0x3f )); o += (char)( 0x80 | (( cp >> 6 ) & 0x3f )); o += (char)( 0x80 | ( cp & 0x3f )); }
}

static std::string utf16_vers_utf8( const unsigned char *p, size_t n, bool be )
{
	std::string o;
	for( size_t i = 0; i + 1 < n; i += 2 )
	{
		unsigned u = be ? ( p[i] << 8 | p[i + 1] ) : ( p[i + 1] << 8 | p[i] );
		if( !u ) break;
		if( u >= 0xd800 && u < 0xdc00 && i + 3 < n )
		{
			unsigned v = be ? ( p[i + 2] << 8 | p[i + 3] ) : ( p[i + 3] << 8 | p[i + 2] );
			u = 0x10000 + (( u - 0xd800 ) << 10 ) + ( v - 0xdc00 );
			i += 2;
		}
		ajoute_utf8( o, u );
	}
	return o;
}

// --- tags ----------------------------------------------------------------------

struct Tags { std::string album_artiste, artiste, titre, genre; };

// ID3v2 text frame: encoding byte, then text. Only the first value of a
// multi-value frame (v2.4 separates them with NUL).
static std::string texte_id3( const unsigned char *p, size_t n )
{
	if( n < 1 ) return "";
	const unsigned char e = p[0];
	++p; --n;
	if( e == 0 ) return latin1_vers_utf8( p, n );
	if( e == 3 ) { size_t k = 0; while( k < n && p[k] ) ++k; return std::string((const char *)p, k ); }
	if( e == 1 && n >= 2 )
	{
		const bool be = ( p[0] == 0xfe && p[1] == 0xff );
		const bool bom = be || ( p[0] == 0xff && p[1] == 0xfe );
		return bom ? utf16_vers_utf8( p + 2, n - 2, be ) : utf16_vers_utf8( p, n, false );
	}
	if( e == 2 ) return utf16_vers_utf8( p, n, true );
	return "";
}

static uint32_t synchsafe( const unsigned char *p )
{
	return ( p[0] & 0x7f ) << 21 | ( p[1] & 0x7f ) << 14 | ( p[2] & 0x7f ) << 7 | ( p[3] & 0x7f );
}

static void lit_id3v2( const std::vector<unsigned char> &b, Tags &t )
{
	if( b.size() < 10 || memcmp( &b[0], "ID3", 3 )) return;
	const int ver = b[3];
	const unsigned flags = b[5];
	size_t fin = 10 + synchsafe( &b[6] );
	if( fin > b.size()) fin = b.size();
	if( flags & 0x80 ) return;		// whole-tag unsynchronisation: rare, skipped
	size_t i = 10;
	if(( flags & 0x40 ) && ver >= 3 && i + 4 <= fin )	// extended header
		i += ( ver == 4 ) ? synchsafe( &b[i] ) : ( 4 + ( b[i] << 24 | b[i + 1] << 16 | b[i + 2] << 8 | b[i + 3] ));
	while( true )
	{
		std::string id; size_t taille, entete;
		if( ver == 2 )
		{
			if( i + 6 > fin ) break;
			id.assign((const char *)&b[i], 3 );
			taille = b[i + 3] << 16 | b[i + 4] << 8 | b[i + 5];
			entete = 6;
		}
		else
		{
			if( i + 10 > fin ) break;
			id.assign((const char *)&b[i], 4 );
			taille = ( ver == 4 ) ? synchsafe( &b[i + 4] ) : (size_t)( b[i + 4] << 24 | b[i + 5] << 16 | b[i + 6] << 8 | b[i + 7] );
			entete = 10;
		}
		if( id[0] == 0 || i + entete + taille > fin ) break;
		const unsigned char *d = &b[i + entete];
		if( id == "TPE2" || id == "TP2" )		t.album_artiste = texte_id3( d, taille );
		else if( id == "TPE1" || id == "TP1" )	t.artiste = texte_id3( d, taille );
		else if( id == "TCON" || id == "TCO" )	t.genre = texte_id3( d, taille );
		else if( id == "TIT2" || id == "TT2" )	t.titre = texte_id3( d, taille );
		i += entete + taille;
	}
}

static void lit_id3v1( const std::vector<unsigned char> &fin, Tags &t )
{
	if( fin.size() < 128 ) return;
	const unsigned char *p = &fin[fin.size() - 128];
	if( memcmp( p, "TAG", 3 )) return;
	std::string titre = latin1_vers_utf8( p + 3, 30 ), artiste = latin1_vers_utf8( p + 33, 30 );
	if( t.titre.empty())   t.titre = titre;
	if( t.artiste.empty()) t.artiste = artiste;
	if( t.genre.empty() && p[127] != 255 )
	{
		char n[8]; snprintf( n, sizeof( n ), "%d", p[127] );
		t.genre = n;
	}
}

// Vorbis comments (OGG and FLAC): little-endian lengths, KEY=value.
static void lit_vorbis( const unsigned char *p, size_t n, Tags &t )
{
	size_t i = 0;
	if( i + 4 > n ) return;
	uint32_t l = p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
	i += 4 + l;
	if( i + 4 > n ) return;
	uint32_t nb = p[i] | p[i + 1] << 8 | p[i + 2] << 16 | (uint32_t)p[i + 3] << 24;
	i += 4;
	for( uint32_t k = 0; k < nb && i + 4 <= n; ++k )
	{
		l = p[i] | p[i + 1] << 8 | p[i + 2] << 16 | (uint32_t)p[i + 3] << 24;
		i += 4;
		if( l > n - i ) break;
		std::string c((const char *)p + i, l );
		i += l;
		size_t eg = c.find( '=' );
		if( eg == std::string::npos ) continue;
		std::string cle = c.substr( 0, eg );
		for( size_t j = 0; j < cle.size(); ++j ) cle[j] = (char)toupper((unsigned char)cle[j] );
		std::string v = c.substr( eg + 1 );
		if(( cle == "ALBUMARTIST" || cle == "ALBUM ARTIST" || cle == "ALBUM_ARTIST" ) && t.album_artiste.empty())
			t.album_artiste = v;
		else if( cle == "ARTIST" && t.artiste.empty())	t.artiste = v;
		else if( cle == "TITLE" && t.titre.empty())		t.titre = v;
		else if( cle == "GENRE" && t.genre.empty())		t.genre = v;
	}
}

static void lit_flac( const std::vector<unsigned char> &b, Tags &t )
{
	if( b.size() < 8 || memcmp( &b[0], "fLaC", 4 )) return;
	size_t i = 4;
	while( i + 4 <= b.size())
	{
		const int type = b[i] & 0x7f;
		const bool dernier = ( b[i] & 0x80 ) != 0;
		const size_t taille = b[i + 1] << 16 | b[i + 2] << 8 | b[i + 3];
		i += 4;
		if( type == 4 )
		{
			lit_vorbis( &b[i], std::min( taille, b.size() - i ), t );
			return;
		}
		i += taille;
		if( dernier ) break;
	}
}

static void lit_ogg( const std::vector<unsigned char> &b, Tags &t )
{
	static const unsigned char marque[7] = { 3, 'v', 'o', 'r', 'b', 'i', 's' };
	for( size_t i = 0; i + 7 <= b.size(); ++i )
		if( !memcmp( &b[i], marque, 7 ))
		{
			lit_vorbis( &b[i + 7], b.size() - i - 7, t );
			return;
		}
}

static void lit_wav( const std::vector<unsigned char> &b, Tags &t )
{
	if( b.size() < 12 || memcmp( &b[0], "RIFF", 4 ) || memcmp( &b[8], "WAVE", 4 )) return;
	size_t i = 12;
	while( i + 8 <= b.size())
	{
		const size_t taille = b[i + 4] | b[i + 5] << 8 | b[i + 6] << 16 | (size_t)b[i + 7] << 24;
		if( !memcmp( &b[i], "LIST", 4 ) && i + 12 <= b.size() && !memcmp( &b[i + 8], "INFO", 4 ))
		{
			size_t j = i + 12, f = std::min( i + 8 + taille, b.size());
			while( j + 8 <= f )
			{
				const size_t l = b[j + 4] | b[j + 5] << 8 | b[j + 6] << 16 | (size_t)b[j + 7] << 24;
				if( j + 8 + l > f ) break;
				std::string v = latin1_vers_utf8( &b[j + 8], l );
				if( !memcmp( &b[j], "IART", 4 )) t.artiste = v;
				else if( !memcmp( &b[j], "INAM", 4 )) t.titre = v;
				else if( !memcmp( &b[j], "IGNR", 4 )) t.genre = v;
				j += 8 + l + ( l & 1 );
			}
			return;
		}
		i += 8 + taille + ( taille & 1 );
	}
}

// --- genre ---------------------------------------------------------------------

// ID3v1 genre numbers (ID3v2 writes them too, as "17" or "(17)") that land
// in Punk or Hip Hop (or plainly rock); any other number is Rock/Other.
static const char *genre_id3( int n )
{
	switch( n )
	{
		case 43: case 121: case 129: case 133:		return "punk";
		case 7: case 15:							return "hip hop";
		case 1: case 6: case 9: case 17: case 20: case 22: case 40: case 47:
		case 56: case 79: case 81: case 91: case 92: case 93: case 94: case 131:
		case 137: case 138: case 141: case 144:		return "rock";
	}
	return "";
}

// The genre tag -> the playlist menu's genres: Punk, Hip Hop, Rock/Other.
// Anything that isn't punk or hip hop (electronic, jazz, untagged...) is
// Other, like the game's own. Punk wins over rock ("punk rock"), rock over
// rap ("rap metal").
static int genre_du_jeu( std::string g )
{
	// "(17)Rock", "(17)", "17": the number's name.
	size_t i = 0;
	while( i < g.size() && ( g[i] == '(' || g[i] == ' ' )) ++i;
	if( i < g.size() && isdigit((unsigned char)g[i] ))
	{
		const int n = atoi( g.c_str() + i );
		size_t f = g.find( ')' );
		std::string reste = ( f != std::string::npos ) ? g.substr( f + 1 ) : "";
		g = reste.empty() ? genre_id3( n ) : reste;
	}
	// Words, lower case, separators as spaces: " hip hop / rap " -> " hip hop rap ".
	std::string m = " ";
	for( size_t k = 0; k < g.size(); ++k )
	{
		const unsigned char c = (unsigned char)g[k];
		m += isalnum( c ) ? (char)tolower( c ) : ' ';
	}
	m += " ";
	struct { const char *mot; int genre; } const mots[] =
	{
		{ " punk", 0 }, { " hardcore", 0 }, { " emo ", 0 }, { " ska ", 0 }, { " oi ", 0 }, { " crust", 0 },
		{ "rock", 2 }, { " metal", 2 }, { "core ", 2 }, { " grunge", 2 }, { " alternative", 2 }, { " alt ", 2 },
		{ " indie", 2 }, { " shoegaze", 2 }, { " stoner", 2 }, { " sludge", 2 }, { " doom", 2 },
		{ " hip hop", 1 }, { " hiphop", 1 }, { " rap ", 1 }, { " trap ", 1 }, { " grime", 1 }, { " drill", 1 },
		{ " boom bap", 1 }, { " gangsta", 1 }, { " horrorcore", 1 },
	};
	for( size_t k = 0; k < sizeof( mots ) / sizeof( mots[0] ); ++k )
		if( m.find( mots[k].mot ) != std::string::npos )
			return mots[k].genre;
	return GENRE_AUTRE;
}

// --- files -------------------------------------------------------------------------

static FILE *ouvre( const Chemin &c )
{
#ifdef _WIN32
	return _wfopen( c.c_str(), L"rb" );
#else
	return fopen( c.c_str(), "rb" );
#endif
}

static void lit_debut_et_fin( const Chemin &c, std::vector<unsigned char> &debut, std::vector<unsigned char> &fin )
{
	FILE *f = ouvre( c );
	if( !f ) return;
	// The tags sit at the start; ID3 tags with cover art can be big, so the
	// first read follows the ID3 size (capped).
	debut.resize( 10 );
	size_t n = fread( &debut[0], 1, 10, f );
	size_t voulu = 512 * 1024;
	if( n == 10 && !memcmp( &debut[0], "ID3", 3 ))
		voulu = std::min<size_t>( 10 + synchsafe( &debut[6] ), 16 * 1024 * 1024 );
	debut.resize( std::max<size_t>( voulu, 10 ));
	n += fread( &debut[10], 1, debut.size() - 10, f );
	debut.resize( n );
	if( fseek( f, -128, SEEK_END ) == 0 )
	{
		fin.resize( 128 );
		fin.resize( fread( &fin[0], 1, 128, f ));
	}
	fclose( f );
}

static std::string extension( const std::string &nom )
{
	size_t p = nom.rfind( '.' );
	std::string e = ( p == std::string::npos ) ? "" : nom.substr( p + 1 );
	for( size_t i = 0; i < e.size(); ++i ) e[i] = (char)tolower((unsigned char)e[i] );
	return e;
}

static void ajoute_fichier( const Chemin &chemin, const std::string &relatif )
{
	const std::string ext = extension( relatif );
	if( ext != "mp3" && ext != "ogg" && ext != "flac" && ext != "wav" )
		return;
	std::vector<unsigned char> debut, fin;
	lit_debut_et_fin( chemin, debut, fin );
	Tags t;
	if( ext == "mp3" )			{ lit_id3v2( debut, t ); lit_id3v1( fin, t ); }
	else if( ext == "flac" )	lit_flac( debut, t );
	else if( ext == "ogg" )		lit_ogg( debut, t );
	else						lit_wav( debut, t );

	// File name: "Artist - Title.mp3", or the whole name as the title.
	std::string base = relatif.substr( relatif.find_last_of( "/\\" ) == std::string::npos ? 0 : relatif.find_last_of( "/\\" ) + 1 );
	base = base.substr( 0, base.rfind( '.' ));
	std::string f_artiste, f_titre = base;
	size_t tiret = base.find( " - " );
	if( tiret != std::string::npos )
	{
		f_artiste = base.substr( 0, tiret );
		f_titre = base.substr( tiret + 3 );
	}

	Piste p;
	p.chemin = chemin;
	p.cle = relatif;
	for( size_t i = 0; i < p.cle.size(); ++i ) p.cle[i] = (char)tolower((unsigned char)p.cle[i] );
	p.bande = vers_jeu( t.album_artiste );
	if( p.bande.empty()) p.bande = vers_jeu( t.artiste );
	if( p.bande.empty()) p.bande = vers_jeu( f_artiste );
	if( p.bande.empty()) p.bande = "Unknown Artist";
	p.titre = vers_jeu( t.titre );
	if( p.titre.empty()) p.titre = vers_jeu( f_titre );
	if( p.titre.empty()) p.titre = "Untitled";
	// The engine's title buffer holds "band: title" in 100 bytes (99 + NUL).
	coupe( p.bande, 44 );
	coupe( p.titre, 97 - (int)p.bande.size());
	p.genre = genre_du_jeu( t.genre );
	s_pistes.push_back( p );
}

#ifdef _WIN32
static std::string utf8( const std::wstring &w )
{
	if( w.empty()) return "";
	int n = WideCharToMultiByte( CP_UTF8, 0, w.c_str(), (int)w.size(), NULL, 0, NULL, NULL );
	std::string s( n, 0 );
	WideCharToMultiByte( CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, NULL, NULL );
	return s;
}

static void parcourt( const std::wstring &dossier, const std::string &relatif, int profondeur )
{
	WIN32_FIND_DATAW d;
	HANDLE h = FindFirstFileW(( dossier + L"\\*" ).c_str(), &d );
	if( h == INVALID_HANDLE_VALUE ) return;
	do
	{
		std::wstring nom = d.cFileName;
		if( nom == L"." || nom == L".." ) continue;
		std::string rel = relatif.empty() ? utf8( nom ) : relatif + "/" + utf8( nom );
		if( d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY )
		{
			if( profondeur < 4 ) parcourt( dossier + L"\\" + nom, rel, profondeur + 1 );
		}
		else
			ajoute_fichier( dossier + L"\\" + nom, rel );
	}
	while( FindNextFileW( h, &d ));
	FindClose( h );
}
#else
static void parcourt( const std::string &dossier, const std::string &relatif, int profondeur )
{
	DIR *d = opendir( dossier.c_str());
	if( !d ) return;
	while( struct dirent *e = readdir( d ))
	{
		std::string nom = e->d_name;
		if( nom == "." || nom == ".." ) continue;
		std::string plein = dossier + "/" + nom;
		std::string rel = relatif.empty() ? nom : relatif + "/" + nom;
		struct stat st;
		if( stat( plein.c_str(), &st )) continue;
		if( S_ISDIR( st.st_mode ))
		{
			if( profondeur < 4 ) parcourt( plein, rel, profondeur + 1 );
		}
		else
			ajoute_fichier( plein, rel );
	}
	closedir( d );
}
#endif

// Sort key for band names, as a music player would: case and punctuation
// ignored ("P.U.T.S." sorts as "puts"), "The" kept (the game files its own
// "The ..." bands under T).
static std::string cle_tri( const std::string &t )
{
	std::string k;
	for( size_t i = 0; i < t.size(); ++i )
	{
		const unsigned char c = (unsigned char)t[i];
		if( isalnum( c )) k += (char)tolower( c );
		else if( c == ' ' && !k.empty() && k[k.size() - 1] != ' ' ) k += ' ';
	}
	return k;
}

static bool par_cle( const Piste &a, const Piste &b )
{
	// Band, then title, then file: the playlist's order.
	const std::string ba = cle_tri( a.bande ), bb = cle_tri( b.bande );
	if( ba != bb ) return ba < bb;
	const std::string ta = cle_tri( a.titre ), tb = cle_tri( b.titre );
	if( ta != tb ) return ta < tb;
	return a.cle < b.cle;
}

static void scanne( void )
{
	if( s_scanne ) return;
	s_scanne = true;
	char *base = SDL_GetBasePath();
	std::string dossier = std::string( base ? base : "" ) + "custom_music";
	SDL_free( base );
#ifdef _WIN32
	int n = MultiByteToWideChar( CP_UTF8, 0, dossier.c_str(), -1, NULL, 0 );
	std::wstring w( n > 0 ? n - 1 : 0, 0 );
	if( n > 1 ) MultiByteToWideChar( CP_UTF8, 0, dossier.c_str(), -1, &w[0], n );
	CreateDirectoryW( w.c_str(), NULL );	// there to be found
	parcourt( w, "", 0 );
#else
	mkdir( dossier.c_str(), 0755 );
	parcourt( dossier, "", 0 );
#endif
	std::sort( s_pistes.begin(), s_pistes.end(), par_cle );
	VLOG( "MUS", "custom music: %d songs in %s", (int)s_pistes.size(), dossier.c_str());
}

// --- script tokens (Gel/Scripting/tokens.h) ----------------------------------------

enum
{
	T_FIN = 0, T_EOL = 1, T_EOLNUM = 2, T_STRUCT = 3, T_FSTRUCT = 4, T_TAB = 5, T_FTAB = 6, T_EGAL = 7,
	T_NOM = 22, T_ENTIER = 23, T_HEX = 24, T_FLOTTANT = 26, T_CHAINE = 27, T_CHAINE_LOC = 28,
	T_VECTEUR = 30, T_PAIRE = 31, T_REPEAT = 33, T_SCRIPT = 35, T_ENDSCRIPT = 36,
	T_ARG = 45, T_NOMCRC = 43, T_JUMP = 46, T_RANDOM = 47, T_RANDOM2 = 55, T_CASE = 62,
	T_RANDOM_NR = 64, T_RANDOM_P = 65, T_RT_C = 67, T_RT_M = 68
};

static uint32_t crc_table[256];

static uint32_t crc( const char *s )		// Crc::GenerateCRCFromString
{
	if( !crc_table[1] )
		for( uint32_t i = 0; i < 256; ++i )
		{
			uint32_t c = i;
			for( int k = 0; k < 8; ++k ) c = ( c & 1 ) ? 0xedb88320u ^ ( c >> 1 ) : c >> 1;
			crc_table[i] = c;
		}
	uint32_t r = 0xffffffffu;
	for( ; *s; ++s )
	{
		char c = *s;
		if( c >= 'A' && c <= 'Z' ) c = c - 'A' + 'a';
		if( c == '/' ) c = '\\';
		r = crc_table[( r ^ (unsigned char)c ) & 0xff] ^ ( r >> 8 );
	}
	return r;
}

static uint32_t lit32( const unsigned char *p ) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

// Size of the token at p (SkipToken); 0 if unknown.
static size_t taille_jeton( const unsigned char *p )
{
	switch( *p )
	{
		case T_NOM: case T_ENTIER: case T_HEX: case T_FLOTTANT: case T_EOLNUM:
		case T_JUMP: case T_RT_C: case T_RT_M:
			return 5;
		case T_VECTEUR: return 13;
		case T_PAIRE: return 9;
		case T_CHAINE: case T_CHAINE_LOC: return 5 + lit32( p + 1 );
		case T_NOMCRC: { size_t n = 5; while( p[n] ) ++n; return n + 1; }
		case T_RANDOM: case T_RANDOM2: case T_RANDOM_NR: case T_RANDOM_P:
			return 5 + 6 * lit32( p + 1 );
		default:
			return ( *p <= 66 ) ? 1 : 0;
	}
}

struct Jeton { size_t pos, taille; };

static bool decoupe( const unsigned char *qb, std::vector<Jeton> &j )
{
	size_t i = 0;
	while( true )
	{
		const size_t t = taille_jeton( qb + i );
		if( !t ) return false;
		j.push_back( Jeton{ i, t } );
		if( qb[i] == T_FIN ) return true;
		i += t;
		if( i > 64 * 1024 * 1024 ) return false;
	}
}

// --- token writer ---------------------------------------------------------------------

struct Ecrit
{
	std::vector<unsigned char> o;
	void octet( unsigned char b ) { o.push_back( b ); }
	void u32( uint32_t v ) { for( int k = 0; k < 4; ++k ) o.push_back((unsigned char)( v >> ( 8 * k ))); }
	void nom( const char *n ) { octet( T_NOM ); u32( crc( n )); }
	void entier( int v ) { octet( T_ENTIER ); u32((uint32_t)v ); }
	void chaine( const std::string &s ) { octet( T_CHAINE ); u32((uint32_t)s.size() + 1 ); for( size_t i = 0; i < s.size(); ++i ) octet((unsigned char)s[i] ); octet( 0 ); }
	void eol() { octet( T_EOL ); }
	void champ_chaine( const char *n, const std::string &s ) { nom( n ); octet( T_EGAL ); chaine( s ); }
	void champ_entier( const char *n, int v ) { nom( n ); octet( T_EGAL ); entier( v ); }
};

// Skips end-of-line tokens from k.
static size_t sans_eol( const unsigned char *qb, const std::vector<Jeton> &j, size_t k )
{
	while( k < j.size() && ( qb[j[k].pos] == T_EOL || qb[j[k].pos] == T_EOLNUM )) ++k;
	return k;
}

static bool est_nom( const unsigned char *qb, const Jeton &t, uint32_t n ) { return qb[t.pos] == T_NOM && lit32( qb + t.pos + 1 ) == n; }

// Edits: at byte position pos, drop 'enleve' bytes and put 'ajout' in.
struct Modif { size_t pos, enleve; std::vector<unsigned char> ajout; };

static bool par_pos( const Modif &a, const Modif &b ) { return a.pos < b.pos; }

static unsigned char *applique( const unsigned char *qb, size_t taille, std::vector<Modif> &m )
{
	std::stable_sort( m.begin(), m.end(), par_pos );
	std::vector<unsigned char> o;
	size_t i = 0;
	for( size_t k = 0; k < m.size(); ++k )
	{
		o.insert( o.end(), qb + i, qb + m[k].pos );
		o.insert( o.end(), m[k].ajout.begin(), m[k].ajout.end());
		i = m[k].pos + m[k].enleve;
	}
	o.insert( o.end(), qb + i, qb + taille );
	unsigned char *r = (unsigned char *)malloc( o.size());
	if( r ) memcpy( r, &o[0], o.size());
	return r;
}

// --- the patches --------------------------------------------------------------------------

// playlist_tracks = [ {...} ... ]: the custom songs go in before ']'.
// The string value of field 'champ' in the struct of tokens [d, f), or "".
static std::string champ_texte( const unsigned char *qb, const std::vector<Jeton> &j, size_t d, size_t f, uint32_t champ )
{
	for( size_t k = d; k + 2 < f; ++k )
		if( est_nom( qb, j[k], champ ) && qb[j[k + 1].pos] == T_EGAL && qb[j[k + 2].pos] == T_CHAINE )
			return std::string((const char *)qb + j[k + 2].pos + 5 );
	return "";
}

// playlist_tracks = [ {...} ... ]: the custom songs are merged in by band
// name, the way the game's own are listed. The game names two of its songs
// by position (locked_track1/2, the unlockable KISS songs, same file): those
// numbers are moved with them; if they aren't found the songs go at the end
// instead, leaving every position as it was.
static void patch_liste( const unsigned char *qb, const std::vector<Jeton> &j, std::vector<Modif> &m )
{
	const uint32_t n_liste = crc( "playlist_tracks" ), n_band = crc( "band" );
	for( size_t k = 0; k + 2 < j.size(); ++k )
	{
		if( !est_nom( qb, j[k], n_liste ) || qb[j[k + 1].pos] != T_EGAL ) continue;
		size_t a = sans_eol( qb, j, k + 2 );
		if( a >= j.size() || qb[j[a].pos] != T_TAB ) continue;

		// The game's entries: token ranges and band names. Find ']'.
		struct Entree { size_t d, f; std::string cle; };
		std::vector<Entree> jeu;
		int niveau = 0;
		size_t e = a + 1;
		for( ; e < j.size(); ++e )
		{
			const unsigned char c = qb[j[e].pos];
			if( c == T_STRUCT || c == T_TAB )
			{
				if( niveau == 0 && c == T_STRUCT ) jeu.push_back( Entree{ e, 0, "" } );
				++niveau;
			}
			else if( c == T_FSTRUCT )
			{
				if( --niveau == 0 && !jeu.empty())
				{
					jeu.back().f = e + 1;
					jeu.back().cle = cle_tri( champ_texte( qb, j, jeu.back().d, e, n_band ));
				}
			}
			else if( c == T_FTAB ) { if( niveau == 0 ) break; --niveau; }
			else if( c == T_FIN ) return;
		}
		if( e >= j.size()) return;
		const int nb = (int)jeu.size();
		const int place = MAX_PISTES_JEU - nb;
		const int n = std::min((int)s_pistes.size(), std::max( place, 0 ));
		s_nb_actives = n;
		if( n < (int)s_pistes.size())
			VLOG( "MUS", "custom music: room for %d of %d songs (the game has %d, the playlist holds %d)",
			      n, (int)s_pistes.size(), nb, MAX_PISTES_JEU );

		// locked_track1 = 33 / locked_track2 = 34: where those ints are.
		size_t verrou[2] = { 0, 0 };
		const uint32_t n_verrou[2] = { crc( "locked_track1" ), crc( "locked_track2" ) };
		for( size_t v = 0; v + 2 < j.size(); ++v )
			for( int w = 0; w < 2; ++w )
				if( est_nom( qb, j[v], n_verrou[w] ) && qb[j[v + 1].pos] == T_EGAL && qb[j[v + 2].pos] == T_ENTIER )
					verrou[w] = v + 2;
		const bool trie = verrou[0] && verrou[1];
		if( !trie )
			VLOG( "MUS", "custom music: locked_track1/2 not in this file, songs go after the game's" );

		// Merge: a custom song goes before the first game song whose band
		// sorts after it (custom songs are already in band order).
		std::vector<int> ordre;		// >= 0: game entry, < 0: custom song -1-i
		std::vector<int> nouvelle( nb );
		int g = 0, p = 0;
		while( g < nb || p < n )
		{
			const bool prendre_perso = p < n &&
				( g >= nb || ( trie && cle_tri( s_pistes[p].bande ) < jeu[g].cle ));
			if( prendre_perso ) ordre.push_back( -1 - p++ );
			else { nouvelle[g] = (int)ordre.size(); ordre.push_back( g++ ); }
		}

		Ecrit w;
		for( size_t i = 0; i < ordre.size(); ++i )
		{
			w.eol();
			if( ordre[i] >= 0 )
			{
				const Entree &x = jeu[ordre[i]];
				for( size_t t = x.d; t < x.f; ++t )
					w.o.insert( w.o.end(), qb + j[t].pos, qb + j[t].pos + j[t].taille );
				continue;
			}
			const int c = -1 - ordre[i];
			char chemin[64];
			snprintf( chemin, sizeof( chemin ), "music\\vag\\songs\\THUGCUSTOM%03d", c );
			w.octet( T_STRUCT );
			w.champ_chaine( "band", s_pistes[c].bande );
			w.champ_chaine( "track_title", s_pistes[c].titre );
			w.champ_entier( "genre", s_pistes[c].genre );
			w.champ_chaine( "path", chemin );
			w.octet( T_FSTRUCT );
		}
		w.eol();
		m.push_back( Modif{ j[a + 1].pos, j[e].pos - j[a + 1].pos, w.o } );
		if( trie )
			for( int v = 0; v < 2; ++v )
			{
				const int ancien = (int)lit32( qb + j[verrou[v]].pos + 1 );
				if( ancien < 0 || ancien >= nb ) continue;
				Ecrit x; x.entier( nouvelle[ancien] );
				m.push_back( Modif{ j[verrou[v]].pos, j[verrou[v]].taille, x.o } );
			}
		VLOG( "MUS", "custom music: %d songs %s the game's %d", n, trie ? "sorted in with" : "added after", nb );
		return;
	}
}

} // namespace

// --- on/off by song name ------------------------------------------------------
//
// thug_playlist.txt next to thug.exe: the songs switched off in the playlist
// menu, one "band: title" per line. The save game keeps on/off as bits by
// position (and only 128 of them); custom songs move the game's own songs
// around and outnumber that, so on the desktop the names decide.

namespace
{
static bool s_liste_lue = false, s_liste_existe = false;
static std::vector<std::string> s_eteints;

static std::string chemin_liste( void )
{
	char *base = SDL_GetBasePath();
	std::string c = std::string( base ? base : "" ) + "thug_playlist.txt";
	SDL_free( base );
	return c;
}

static void lit_liste( void )
{
	if( s_liste_lue ) return;
	s_liste_lue = true;
	FILE *f = fopen( chemin_liste().c_str(), "r" );
	if( !f ) return;
	s_liste_existe = true;
	char l[256];
	while( fgets( l, sizeof( l ), f ))
	{
		size_t n = strlen( l );
		while( n && ( l[n - 1] == '\n' || l[n - 1] == '\r' )) l[--n] = 0;
		if( n && l[0] != ';' ) s_eteints.push_back( l );
	}
	fclose( f );
}
} // namespace

extern "C" int custom_music_playlist_known( void )
{
	lit_liste();
	return s_liste_existe;
}

extern "C" int custom_music_playlist_off( const char *title )
{
	lit_liste();
	return title && std::find( s_eteints.begin(), s_eteints.end(), std::string( title )) != s_eteints.end();
}

extern "C" void custom_music_playlist_set( const char *title, int off )
{
	if( !title ) return;
	lit_liste();
	std::vector<std::string>::iterator it = std::find( s_eteints.begin(), s_eteints.end(), std::string( title ));
	const bool est = it != s_eteints.end();
	if( est == ( off != 0 ) && s_liste_existe ) return;
	if( off && !est ) s_eteints.push_back( title );
	if( !off && est ) s_eteints.erase( it );
	FILE *f = fopen( chemin_liste().c_str(), "w" );
	if( !f ) return;
	fputs( "; Songs switched off in the playlist menu (written by the game).\n", f );
	for( size_t i = 0; i < s_eteints.size(); ++i )
		fprintf( f, "%s\n", s_eteints[i].c_str());
	fclose( f );
	s_liste_existe = true;
}

// The sound options' "Soundtrack" item (the Xbox's own user-soundtrack
// switch): the whole theme_menu_add_item { ... id = menu_soundtrack ... }
// call is taken out, so the menu never shows it.
static void patch_soundtrack( const unsigned char *qb, const std::vector<Jeton> &j, std::vector<Modif> &m )
{
	const uint32_t ajoute = crc( "theme_menu_add_item" ), id = crc( "id" ), menu = crc( "menu_soundtrack" );
	for( size_t k = 0; k + 1 < j.size(); ++k )
	{
		if( !est_nom( qb, j[k], ajoute )) continue;
		const size_t d = sans_eol( qb, j, k + 1 );
		if( d >= j.size() || qb[j[d].pos] != T_STRUCT ) continue;
		int niveau = 0;
		size_t f = d;
		for( ; f < j.size(); ++f )
		{
			const unsigned char t = qb[j[f].pos];
			if( t == T_STRUCT ) ++niveau;
			else if( t == T_FSTRUCT && --niveau == 0 ) break;
			else if( t == T_FIN ) break;
		}
		if( f >= j.size() || qb[j[f].pos] != T_FSTRUCT ) continue;
		bool trouve = false;
		for( size_t n = d; n + 2 < f; ++n )
			if( est_nom( qb, j[n], id ) && qb[j[n + 1].pos] == T_EGAL && est_nom( qb, j[n + 2], menu )) trouve = true;
		if( !trouve ) continue;
		Modif x;
		x.pos = j[k].pos;
		x.enleve = j[f].pos + j[f].taille - j[k].pos;
		m.push_back( x );
		VLOG( "MUS", "removed the Soundtrack menu item" );
		k = f;
	}
}

// Story pause menu: a "Change Skater" item before "View Goals". It runs the
// game's own load_pro_skater with name = desktop_next_skater, which
// SelectCurrentSkater (skfuncs.cpp) turns into the next unlocked skater.
static void patch_change_skater( const unsigned char *qb, const std::vector<Jeton> &j, std::vector<Modif> &m )
{
	const uint32_t item = crc( "make_sprite_menu_item" ), id = crc( "id" ), chapitres = crc( "menu_chapters" );
	for( size_t k = 2; k < j.size(); ++k )
	{
		if( !est_nom( qb, j[k], chapitres ) || qb[j[k - 1].pos] != T_EGAL || !est_nom( qb, j[k - 2], id )) continue;
		size_t d = k;
		while( d > 0 && k - d < 12 && !est_nom( qb, j[d], item )) --d;
		if( !est_nom( qb, j[d], item )) return;
		Ecrit w;
		w.nom( "make_sprite_menu_item" );
		w.champ_chaine( "text", "Change Skater" );
		w.nom( "id" ); w.octet( T_EGAL ); w.nom( "menu_desktop_skater" );
		w.nom( "pad_choose_script" ); w.octet( T_EGAL ); w.nom( "load_pro_skater" );
		w.nom( "pad_choose_params" ); w.octet( T_EGAL ); w.octet( T_STRUCT );
		w.nom( "name" ); w.octet( T_EGAL ); w.nom( "desktop_next_skater" );
		w.octet( T_FSTRUCT );
		w.eol();
		w.nom( "make_text_sprite" );
		w.nom( "texture" ); w.octet( T_EGAL ); w.octet( T_ARG ); w.nom( "edit_skater_icon" );
		w.nom( "parent" ); w.octet( T_EGAL ); w.nom( "menu_desktop_skater" );
		w.eol();
		m.push_back( Modif{ j[d].pos, 0, w.o } );
		VLOG( "MUS", "pause menu: Change Skater added" );
		return;
	}
}

// --- a little script compiler for the menus added below -------------------------
//
// Enough of the .q syntax for menu scripts: names, "strings", numbers,
// (x,y) pairs, = { } [ ] ( ) ,, <name> arguments, and the keywords used.

static void compile_q( Ecrit &w, const char *t )
{
	static const struct { const char *mot; unsigned char jeton; } mots[] = {
		{ "script", T_SCRIPT }, { "endscript", T_ENDSCRIPT }, { "if", 37 }, { "else", 38 },
		{ "endif", 40 }, { "return", 41 }, { "NOT", 57 }, { "begin", 0x20 }, { "repeat", 0x21 },
		{ "break", 0x22 },	// was compiled as a call to a script named break: Obj_CycleAnim NumCycles never ended
		{ "case", T_CASE } };
	while( *t )
	{
		const char c = *t;
		if( c == '\n' ) { w.eol(); ++t; continue; }
		if( c == ' ' || c == '\t' || c == '\r' ) { ++t; continue; }
		if( c == '"' )
		{
			const char *f = strchr( t + 1, '"' );
			w.chaine( std::string( t + 1, f ));
			t = f + 1;
			continue;
		}
		if( c == '(' )
		{
			float x, y, z; int n = 0;
			if( sscanf( t, "(%f,%f,%f)%n", &x, &y, &z, &n ) == 3 && n > 0 )
			{
				w.octet( T_VECTEUR );
				const float v[3] = { x, y, z };
				for( int i = 0; i < 3; ++i ) { uint32_t u; memcpy( &u, &v[i], 4 ); w.u32( u ); }
				t += n;
				continue;
			}
			n = 0;
			if( sscanf( t, "(%f,%f)%n", &x, &y, &n ) == 2 && n > 0 )
			{
				w.octet( T_PAIRE );
				uint32_t a, b; memcpy( &a, &x, 4 ); memcpy( &b, &y, 4 );
				w.u32( a ); w.u32( b );
				t += n;
				continue;
			}
			w.octet( 14 ); ++t; continue;
		}
		if( c == ')' ) { w.octet( 15 ); ++t; continue; }
		if( c == '{' ) { w.octet( T_STRUCT ); ++t; continue; }
		if( c == '}' ) { w.octet( T_FSTRUCT ); ++t; continue; }
		if( c == '[' ) { w.octet( T_TAB ); ++t; continue; }
		if( c == ']' ) { w.octet( T_FTAB ); ++t; continue; }
		if( c == '=' ) { w.octet( T_EGAL ); ++t; continue; }
		if( c == ',' ) { w.octet( 9 ); ++t; continue; }
		if( c == ':' ) { w.octet( 0x42 ); ++t; continue; }
		if( c == '+' ) { w.octet( 11 ); ++t; continue; }
		if( c == '>' && ( t[1] == ' ' || t[1] == '\t' )) { w.octet( 20 ); ++t; continue; }	// greater than
		if( c == '-' && ( t[1] == ' ' || t[1] == '\t' )) { w.octet( 10 ); ++t; continue; }
		if( !strncmp( t, "<...>", 5 ))	// all the script's params
		{
			w.octet( 0x2c );
			t += 5;
			continue;
		}
		if( c == '<' )
		{
			const char *f = strchr( t, '>' );
			w.octet( T_ARG );
			w.nom( std::string( t + 1, f ).c_str());
			t = f + 1;
			continue;
		}
		const char *d = t;
		while( *t && !strchr( " \t\r\n\"(){}[]=<,:", *t )) ++t;
		const std::string m( d, t );
		if( m[0] == '#' )	// a checksum given as #hex (names with spaces)
		{
			w.octet( T_NOM ); w.u32((uint32_t)strtoul( m.c_str() + 1, NULL, 16 ));
			continue;
		}
		if( isdigit((unsigned char)m[0] ) || ( m[0] == '-' && m.size() > 1 ))
		{
			if( m.find( '.' ) != std::string::npos )
			{
				const float f = (float)atof( m.c_str());
				uint32_t u; memcpy( &u, &f, 4 );
				w.octet( T_FLOTTANT ); w.u32( u );
			}
			else
				w.entier( atoi( m.c_str()));
			continue;
		}
		bool fait = false;
		for( size_t k = 0; k < sizeof( mots ) / sizeof( mots[0] ); ++k )
			if( m == mots[k].mot ) { w.octet( mots[k].jeton ); fait = true; break; }
		if( !fait ) w.nom( m.c_str());
	}
}

// Story "Change Player Model" (desktop): Pause > Edit Skater/Tricks gets the
// item, under Edit Appearance (created skater) or on its own (a pro in use);
// it opens a list like the cheats menu, one line per unlocked skater (built
// by DesktopAddModelItems, skfuncs.cpp); picking one switches to it and Back
// returns to Edit Skater. Names only, centred; ignore_width keeps the list
// out of widest_menu_item_width, which later menus size themselves from.
static const char *s_menu_modele =
	"script desktop_model_menu\n"
	"if ObjectExists id = current_menu_anchor\n"
	"DestroyScreenElement id = current_menu_anchor\n"
	"endif\n"
	"FormatText ChecksumName = title_icon \"%i_edit_skater\" i = ( THEME_PREFIXES [ current_theme_prefix ] )\n"
	"make_new_themed_scrolling_menu title = \"PLAYER MODEL\" title_icon = <title_icon> dims = (600,237) pos = (229,80) right_bracket_z = 1\n"
	"SetScreenElementProps { id = sub_menu event_handlers = [ { pad_back generic_menu_pad_back params = { callback = edit_skater_options_menu } } ] }\n"
	"create_helper_text generic_helper_text\n"
	"kill_start_key_binding\n"
	"DesktopAddModelItems\n"
	"finish_themed_scrolling_menu bg_width = 4 time = 0.2\n"
	"if GotParam focus_id\n"
	"FireEvent type = focus target = sub_vmenu data = { child_id = <focus_id> }\n"
	"endif\n"
	"endscript\n"
	"script desktop_model_item\n"
	"theme_menu_add_item text = <display_name> id = <item_id> highlight_bar_scale = (2.8,0.8) centered ignore_width no_bg pad_choose_script = desktop_pick_model pad_choose_params = { name = <name> focus_id = <item_id> }\n"
	"endscript\n"
	"script desktop_pick_model\n"
	"if DesktopSelectSkater name = <name>\n"
	"RefreshSkaterModel profile = 0 skater = 0\n"
	"endif\n"
	"desktop_model_menu focus_id = <focus_id>\n"
	"endscript\n";

static const char *s_item_modele =
	"\nif GameModeEquals is_career\n"
	"if NOT DesktopDemented\n"		// Demented: the dealt skater is final
	"make_theme_menu_item { text = \"Change Player Model\" id = menu_desktop_model pad_choose_script = desktop_model_menu }\n"
	"endif\n"
	"endif\n";

static void patch_player_model( const unsigned char *qb, const std::vector<Jeton> &j, std::vector<Modif> &m )
{
	const uint32_t n_script = crc( "edit_skater_options_menu" ), n_apparence = crc( "menu_edit_appearance" ),
		n_courant = crc( "current_skater" ), n_custom = crc( "custom" );
	size_t k = 0;
	for( ; k + 1 < j.size(); ++k )
		if( qb[j[k].pos] == T_SCRIPT && est_nom( qb, j[k + 1], n_script )) break;
	if( k + 1 >= j.size()) return;
	size_t fin = k;
	while( fin < j.size() && qb[j[fin].pos] != T_ENDSCRIPT ) ++fin;
	if( fin >= j.size()) return;

	// if ( <current_skater> = custom ) ... endif: its endif.
	size_t si = 0;
	for( size_t a = k; a + 4 < fin; ++a )
		if( qb[j[a].pos] == 37 )
		{
			size_t b = a + 1;
			while( b < a + 6 && b < fin && !( qb[j[b].pos] == T_ARG && est_nom( qb, j[b + 1], n_courant ))) ++b;
			if( b < a + 6 && b + 3 < fin && qb[j[b + 2].pos] == T_EGAL && est_nom( qb, j[b + 3], n_custom )) { si = a; break; }
		}
	if( !si ) { VLOG( "MUS", "edit skater menu: current_skater test not found" ); return; }
	size_t endif_ = 0;
	int niveau = 0;
	bool sinon = false;
	for( size_t a = si; a < fin; ++a )
	{
		const unsigned char t = qb[j[a].pos];
		if( t == 37 ) ++niveau;
		else if( t == 38 && niveau == 1 ) sinon = true;
		else if( t == 40 && --niveau == 0 ) { endif_ = a; break; }
	}
	if( !endif_ || sinon ) { VLOG( "MUS", "edit skater menu: layout not as expected" ); return; }

	// After the Edit Appearance item's { ... }.
	size_t apres = 0;
	for( size_t a = si; a + 2 < endif_; ++a )
		if( est_nom( qb, j[a], n_apparence ))
		{
			int n = 0;
			size_t b = a;
			while( b > si && qb[j[b].pos] != T_STRUCT ) --b;
			for( ; b < endif_; ++b )
			{
				if( qb[j[b].pos] == T_STRUCT ) ++n;
				else if( qb[j[b].pos] == T_FSTRUCT && --n == 0 ) { apres = b + 1; break; }
			}
			break;
		}
	if( !apres ) { VLOG( "MUS", "edit skater menu: Edit Appearance not found" ); return; }

	Ecrit w1; compile_q( w1, s_item_modele );
	m.push_back( Modif{ j[apres].pos, 0, w1.o } );
	Ecrit w2; w2.octet( 38 ); compile_q( w2, s_item_modele );
	m.push_back( Modif{ j[endif_].pos, 0, w2.o } );
	Ecrit w3; w3.eol(); compile_q( w3, s_menu_modele );
	m.push_back( Modif{ j.back().pos, 0, w3.o } );
	VLOG( "MUS", "edit skater menu: Change Player Model added" );
}

// Story wardrobe (desktop, Marcus's call): chapters no longer dress the
// skater (Birdhouse / Peralta team shirts, Russian coat; change_clothes in
// chapter_info.qb), and a pro picked with Change Player Model keeps their
// own board rather than getting Muska's deck (change_deck_to_muska).
static const char *s_debut_habits = "return\n";
static const char *s_debut_planche =
	"select_skater_get_current_skater_name\n"
	"if NOT ( <current_skater> = custom )\n"
	"return\n"
	"endif\n";

// Air shuffle (as in THUG Pro / Re-THAWed): off the board in the air (a
// caveman), the boneless input (Up + X X) puts you back on the board with a
// small pop. It leaves walking, so it's once per caveman; it ends in plain
// Airborne, so you can go off the board again and shuffle again.
static const char *s_air_shuffle =
	"script WalkingAirShuffle\n"
	"SkaterLoopingSound_TurnOff\n"
	"Walk_ScaleAnimSpeed Off\n"
	"CleanUp_WalkingtoSkating\n"
	"PerhapsAwardCaveman\n"
	"Jump desktop_air_shuffle\n"
	"Vibrate Actuator = 1 Percent = 80 duration = 0.1\n"
	"PlaySound boneless09 pitch = 85\n"				// the boneless pop
	"SetTrickName \"Air Shuffle\"\n"
	"SetTrickScore 100\n"
	"Display\n"
	// the grind shuffle's bottom-left popup (grindscripts.qb Awardshuffle)
	"if NOT InSplitscreenGame\n"
	"Create_Panel_Message text = \"Shuffle Bonus\" id = perfect rgba = [ 50 120 200 128 ] pos = (110,340) style = perfect_style\n"
	"Create_Panel_Message text = \"+100 Points\" id = perfect2 rgba = [ 50 120 200 100 ] pos = (110,360) style = perfect_style\n"
	"else\n"
	"PerfectSloppy_2p text = \"Shuffle!\" rgb = [ 50 120 50 128 ]\n"
	"endif\n"
	"PlayAnim Anim = Boneless BlendPeriod = 0.2\n"
	"WaitAnimWhilstChecking\n"
	"Goto Airborne\n"
	"endscript\n";

static void patch_air_shuffle( const unsigned char *qb, const std::vector<Jeton> &j, std::vector<Modif> &m )
{
	const uint32_t n = crc( "WalkAirTricks" );
	for( size_t k = 0; k + 2 < j.size(); ++k )
	{
		if( !est_nom( qb, j[k], n ) || qb[j[k + 1].pos] != T_EGAL || qb[j[k + 2].pos] != T_TAB ) continue;
		if( k > 0 && qb[j[k - 1].pos] != T_EOL && qb[j[k - 1].pos] != T_EOLNUM ) continue;	// the definition
		Ecrit w1; compile_q( w1, s_air_shuffle );
		m.push_back( Modif{ j[k].pos, 0, w1.o } );
		Ecrit w2; w2.eol(); compile_q( w2, "{ Trigger = { TapTwiceRelease , Up , X , 500 } Scr = WalkingAirShuffle }" );
		m.push_back( Modif{ j[k + 2].pos + j[k + 2].taille, 0, w2.o } );
		VLOG( "MUS", "air shuffle added" );
		return;
	}
}

// Wallie boostplant as in ReTHAWed (walltricks.qb, Marcus 2026-11-14): in a
// wallride, Up + X once (PressAndRelease) instead of Up + X X, the wallie
// pushes off the wall at 35 (THUG 40) so plants chain up a wall, and the
// trick queue is cleared at the plant. ReTHAWed's "Boostplant xN" message
// is left out (nothing on screen Marcus didn't ask for).
static void patch_boostplant( const unsigned char *qb, const std::vector<Jeton> &j, std::vector<Modif> &m )
{
	const uint32_t n = crc( "WallRideTricks" ), tap2 = crc( "TapTwiceRelease" ), sortie = crc( "Wall_Ride_Jump_Out_Speed" );
	for( size_t k = 0; k + 2 < j.size(); ++k )
	{
		if( est_nom( qb, j[k], sortie ) && qb[j[k + 1].pos] == T_EGAL && qb[j[k + 2].pos] == T_ENTIER
		 && ( k == 0 || qb[j[k - 1].pos] == T_EOL || qb[j[k - 1].pos] == T_EOLNUM ))
		{
			Ecrit w; w.octet( T_ENTIER ); w.u32( 35 );
			m.push_back( Modif{ j[k + 2].pos, j[k + 2].taille, w.o } );
			VLOG( "MUS", "wallie: jump out speed 35" );
			continue;
		}
		if( !est_nom( qb, j[k], n ) || qb[j[k + 1].pos] != T_EGAL ) continue;
		if( k > 0 && qb[j[k - 1].pos] != T_EOL && qb[j[k - 1].pos] != T_EOLNUM ) continue;	// the definition
		size_t e = k + 2;
		while( e < j.size() && qb[j[e].pos] != T_EOL && qb[j[e].pos] != T_EOLNUM && qb[j[e].pos] != T_TAB ) ++e;
		int prof = 0;
		for( ; e < j.size(); ++e )
		{
			const unsigned char c = qb[j[e].pos];
			if( c == T_TAB ) ++prof;
			else if( c == T_FTAB && --prof == 0 ) break;
			else if( est_nom( qb, j[e], tap2 ))
			{
				Ecrit w; w.nom( "PressAndRelease" );
				m.push_back( Modif{ j[e].pos, j[e].taille, w.o } );
				VLOG( "MUS", "wallie plant: single tap" );
			}
		}
		return;
	}
}

// Pause menu: Demented's own items (the Extras menu is gone, Marcus 2026-11-09).
static const char *s_item_pause =
	// Demented: the trick list, read only (the game's own View Tricks mode)
	"if DesktopDemented\n"
	"make_sprite_menu_item text = \"View Tricks\" id = menu_desktop_view_tricks pad_choose_script = create_edit_tricks_menu\n"
	"make_text_sprite texture = <edit_skater_icon> parent = menu_desktop_view_tricks\n"
	"make_sprite_menu_item text = \"View Stats\" id = menu_desktop_view_stats pad_choose_script = desktop_demented_stats\n"
	"make_text_sprite texture = <edit_skater_icon> parent = menu_desktop_view_stats\n"
	"endif\n";

// Pro Skater 3 career: THPS3's own trick tables (its groundtricks,
// grindscripts and liptricks scripts), handed to the trick system instead of
// THUG's by desktop_rules_tricks (Code/Sk/Modules/Skate/desktop_rules.cpp).
static const char *s_th3_rules =
	"desktop_th3_r_GroundTricks = [\n"
	"{ Trigger = { Press , R2 , 20 } scr = ToggleSwitchRegular }\n"
	"{ Trigger = { Press , L2 , 20 } scr = ToggleNollieRegular }\n"
	"{ Trigger = { PressAndRelease , up , X , 300 } scr = NoComply params = { name = \"No Comply\" score = 100 } }\n"
	"{ Trigger = { HoldTwoAndPress , R1 , L1 , Triangle , 500 } scr = Props params = { string_id = props_string } }\n"
	"{ Trigger = { HoldTwoAndPress , R1 , L1 , Square , 500 } scr = Taunt params = { Anim = Taunt1 string_id = your_daddy_string } }\n"
	"{ Trigger = { HoldTwoAndPress , R1 , L1 , Circle , 500 } scr = Taunt params = { Anim = Taunt2 string_id = no_way_string } }\n"
	"]\n"
	"desktop_th3_r_ManualBranches = [\n"
	"{ Trigger = { Press , R2 , 200 } Trick_Gturn2 }\n"
	"]\n"
	"desktop_th3_r_NoseManualBranches = [\n"
	"{ Trigger = { Press , R2 , 200 } Trick_Gturn }\n"
	"]\n"
	"desktop_th3_r_FlatlandBranches = [\n"
	"{ Trigger = { TripleInOrder , left , right , Triangle , 500 } Trick_AntiCasper }\n"
	"{ Trigger = { TripleInOrder , right , left , Triangle , 500 } Trick_Casper }\n"
	"{ Trigger = { TripleInOrder , a = left , b = left , Triangle , 500 } Trick_ToRail }\n"
	"{ Trigger = { TripleInOrder , a = right , b = right , Triangle , 500 } Trick_Truckstand }\n"
	"{ Trigger = { TripleInOrder , a = right , b = right , Circle , 500 } Trick_Handstand }\n"
	"]\n"
	"desktop_th3_r_ToRail_Branches = [\n"
	"{ Trigger = { AirTrickLogic , left , Square , 500 } scr = ManualLink params = { name = \"Rail Flip\" score = 500 Anim = RailFlip BalanceAnim = Primo_Range Extratricks = FlatLandBranches ExtraTricks2 = ToRail_Branches parent = \"To Rail\" extrapercent = 100 Trickslack = 0 IsExtra } }\n"
	"]\n"
	"desktop_th3_r_CasperBranches = [\n"
	"{ Trigger = { AirTrickLogic , left , Square , 500 } scr = ManualLink params = { name = \"Casper Flip\" score = 500 Anim = CasperFlip BalanceAnim = Casper_Range OutAnim = Casper_out BoardFlipAfter BoardRotate = 1 Speed = 0.85 Extratricks = FlatLandBranches ExtraTricks2 = CasperBranches parent = \"Casper\" extrapercent = 100 Trickslack = 0 IsExtra } }\n"
	"]\n"
	"desktop_th3_r_HandstandBranches = [\n"
	"{ Trigger = { AirTrickLogic , left , Square , 500 } scr = ManualLink params = { name = \"Handflip\" score = 500 Anim = HStandFliptoHStand BalanceAnim = HandstandHandFlip_Range OutAnim = HandstandHandFlip_out Extratricks = FlatLandBranches ExtraTricks2 = HandstandBranches parent = \"HandStand\" extrapercent = 100 Trickslack = 0 IsExtra } }\n"
	"]\n"
	"desktop_th3_r_TruckstandBranches = [\n"
	"{ Trigger = { AirTrickLogic , left , Square , 500 } scr = ManualLink params = { name = \"Truckstand Flip\" score = 500 Anim = Truckstand_Flip BalanceAnim = Truckstand_Range OutAnim = Truckstand_Out Extratricks = FlatLandBranches ExtraTricks2 = TruckstandBranches parent = \"TruckStand\" extrapercent = 100 Trickslack = 0 IsExtra } }\n"
	"{ Trigger = { TripleInOrder , a = right , b = right , Triangle , 500 } scr = ManualLink params = { name = \"Truck Spin\" score = 1000 Anim = Truckstand_Init BalanceAnim = Truckstand_Range OutAnim = Truckstand_Out Extratricks = FlatLandBranches ExtraTricks2 = TruckstandBranches parent = \"TruckStand\" Trickslack = 0 IsExtra } }\n"
	"{ Trigger = { HoldTwoAndPress , R2 , L2 , Triangle , 500 } scr = ManualLink params = { name = \"Pogo to Hair Flip\" RodneyOnly score = 1500 Anim = Sweet BalanceAnim = Truckstand_Range OutAnim = Truckstand_Out Extratricks = FlatLandBranches ExtraTricks2 = TruckstandBranches parent = \"TruckStand\" Trickslack = 0 IsExtra } }\n"
	"]\n"
	"desktop_th3_r_5050_FS = [\n"
	"{ Trigger = { TripleInOrder , a = up , b = up , Triangle , 300 } scr = Trick_NoseBluntSlide_FS params = { name = \"FS Nosebluntslide\" IsExtra = yes } }\n"
	"{ Trigger = { TripleInOrder , a = down , b = down , Triangle , 300 } scr = Trick_Bluntslide_FS params = { name = \"FS Bluntslide\" IsExtra = yes } }\n"
	"{ Trigger = { AirTrickLogic , up , Triangle , 200 } scr = Trick_Nosegrind_FS params = { name = \"FS Nosegrind\" IsExtra = yes } }\n"
	"{ Trigger = { AirTrickLogic , down , Triangle , 200 } scr = Trick_5_0_FS params = { name = \"FS 5-0\" IsExtra = yes } }\n"
	"]\n"
	"desktop_th3_r_Nose_FS = [\n"
	"{ Trigger = { TripleInOrder , a = up , b = up , Triangle , 300 } scr = Trick_NoseBluntSlide_FS params = { name = \"FS Nosebluntslide\" IsExtra = yes } }\n"
	"{ Trigger = { TripleInOrder , up , down , Triangle , 300 } scr = Trick_Crooked_FS params = { name = \"FS Crooked\" IsExtra = yes } }\n"
	"{ Trigger = { InOrder , a = Circle , b = Circle , 250 } scr = Trick_NGCrook_FS params = { name = \"FS Overcrook\" IsExtra = yes } }\n"
	"{ Trigger = { InOrder , a = Square , b = Square , 250 } scr = Trick_Noseslide_FS_ok params = { name = \"FS Noseslide\" IsExtra = yes } }\n"
	"]\n"
	"desktop_th3_r_Tail_FS = [\n"
	"{ Trigger = { TripleInOrder , a = down , b = down , Triangle , 300 } scr = Trick_Bluntslide_FS params = { name = \"FS Bluntslide\" IsExtra = yes } }\n"
	"{ Trigger = { TripleInOrder , down , up , Triangle , 300 } scr = Trick_Smith_FS params = { name = \"FS Smith\" IsExtra = yes } }\n"
	"{ Trigger = { InOrder , a = Circle , b = Circle , 250 } scr = Trick_Feeble_FS params = { name = \"FS Feeble\" IsExtra = yes } }\n"
	"{ Trigger = { InOrder , a = Square , b = Square , 250 } scr = Trick_Tailslide_FS_ok params = { name = \"FS Tailslide\" IsExtra = yes } }\n"
	"]\n"
	"desktop_th3_r_5050_BS = [\n"
	"{ Trigger = { TripleInOrder , a = up , b = up , Triangle , 300 } scr = Trick_NoseBluntSlide_BS params = { name = \"BS Nosebluntslide\" IsExtra = yes } }\n"
	"{ Trigger = { TripleInOrder , a = down , b = down , Triangle , 300 } scr = Trick_Bluntslide_BS params = { name = \"BS Bluntslide\" IsExtra = yes } }\n"
	"{ Trigger = { AirTrickLogic , up , Triangle , 200 } scr = Trick_Nosegrind_BS params = { name = \"BS Nosegrind\" IsExtra = yes } }\n"
	"{ Trigger = { AirTrickLogic , down , Triangle , 200 } scr = Trick_5_0_BS params = { name = \"BS 5-0\" IsExtra = yes } }\n"
	"]\n"
	"desktop_th3_r_Nose_BS = [\n"
	"{ Trigger = { TripleInOrder , a = up , b = up , Triangle , 300 } scr = Trick_NoseBluntSlide_BS params = { name = \"BS Nosebluntslide\" IsExtra = yes } }\n"
	"{ Trigger = { TripleInOrder , up , down , Triangle , 300 } scr = Trick_Crooked_BS params = { name = \"BS Crooked\" IsExtra = yes } }\n"
	"{ Trigger = { InOrder , a = Circle , b = Circle , 250 } scr = Trick_NGCrook_BS params = { name = \"BS Overcrook\" IsExtra = yes } }\n"
	"{ Trigger = { InOrder , a = Square , b = Square , 250 } scr = Trick_Noseslide_BS_ok params = { name = \"BS Noseslide\" IsExtra = yes } }\n"
	"]\n"
	"desktop_th3_r_Tail_BS = [\n"
	"{ Trigger = { TripleInOrder , a = down , b = down , Triangle , 300 } scr = Trick_Bluntslide_BS params = { name = \"BS Bluntslide\" IsExtra = yes } }\n"
	"{ Trigger = { TripleInOrder , down , up , Triangle , 300 } scr = Trick_Smith_BS params = { name = \"BS Smith\" IsExtra = yes } }\n"
	"{ Trigger = { InOrder , a = Circle , b = Circle , 250 } scr = Trick_Feeble_BS params = { name = \"BS Feeble\" IsExtra = yes } }\n"
	"{ Trigger = { InOrder , a = Square , b = Square , 250 } scr = Trick_Tailslide_BS_ok params = { name = \"BS Tailslide\" IsExtra = yes } }\n"
	"]\n"
	"desktop_th3_r_KickflipExtras = [\n"
	"{ Trigger = { Press , Square , 300 } scr = FlipTrick params = { name = \"Double Kickflip\" score = 500 Anim = DoubleKickflip Nollie = DoubleNollieKickflip Extratricks = TripleKickflip Trickslack = 15 IsExtra UseCurrent } }\n"
	"{ Trigger = { AirTrickLogic , Circle , right , 300 } scr = FlipGrabBlend params = { name = \"Kickflip to Indy\" score = 400 Anim1 = KickFlipBlendFS Anim2 = Indy IsExtra } }\n"
	"{ Trigger = { AirTrickLogic , Circle , up , 300 } scr = FlipGrabBlend params = { name = \"Kickflip to Crail\" score = 400 Anim1 = KickFlipBlendFS Anim2 = Crail IsExtra GrabStart = 5 Speed = 1 } }\n"
	"]\n"
	// THPS3's Kickflip to Indy / Crail (THUG kept the inputs and the
	// animations but dropped this script)
	"script FlipGrabBlend\n"
	"if NOT GotParam GrabStart\n"
	"GrabStart = 10\n"
	"endif\n"
	"ClearException Ollied\n"
	"ClearManualTrick\n"
	"ClearExtraGrindTrick\n"
	"KillExtraTricks\n"
	"BailOn\n"
	"LaunchStateChangeEvent state = Skater_InAir\n"
	"LaunchSubStateEntryEvent SubState = grab\n"
	"OnExitRun ExitGrabTrick\n"
	"LaunchExtraMessage\n"
	"PlayAnim Anim = <Anim1> Blendperiod = 0.3 from = current\n"
	"SetTrickName <name>\n"
	"SetTrickScore <score>\n"
	"display\n"
	"wait 15 frames\n"
	"PlayAnim Anim = <Anim2> from = <GrabStart> To = end Blendperiod = 0.3 Speed = 1.5\n"
	"WaitAnim 10 frames fromend\n"
	"DoNextTrick\n"
	"WaitAnimFinished\n"
	"Obj_PlayAnim Anim = <Anim2> backwards Blendperiod = 0.2 Speed = 1.5\n"
	"WaitAnim 10 frames fromend\n"
	"BailOff\n"
	"WaitAnimWhilstChecking\n"
	"Goto AirBorne\n"
	"endscript\n"
	// headless test runs only (desktop_rules_selftest): a plain and a special manual
	"script desktop_rules_selftest_manual\n"
	"wait 1 second\n"
	"MakeSkaterGoto Manual params = { name = \"Manual\" score = 100 initanim = Manual FromAirAnim = ManualFromAir BalanceAnim = Manual_Range OffMeterTop = ManualLand OffMeterBottom = ManualBail ExtraTricks2 = ManualBranches Extratricks = FlatLandBranches CheckCheese }\n"
	"wait 3 seconds\n"
	"MakeSkaterGoto Manual params = { name = \"Casper\" score = 1250 IsSpecial initanim = Casper_Init FromAirAnim = Casper_Init BalanceAnim = Casper_Range OutAnim = Casper_out OffMeterTop = ManualLand OffMeterBottom = NoseManualBail BoardRotate ExtraTricks2 = CasperBranches Extratricks = FlatLandBranches }\n"
	"endscript\n"
	"desktop_th3_r_LipTrickExtras = [\n"
	"{ Trigger = { TripleInOrder , a = left , b = left , Triangle , 500 } Trick_BSFootplant }\n"
	"{ Trigger = { TripleInOrder , a = right , b = right , Triangle , 500 } Trick_AxleStall }\n"
	"{ Trigger = { TripleInOrder , left , right , Triangle , 500 } Trick_Disaster }\n"
	"{ Trigger = { TripleInOrder , right , left , Triangle , 500 } scr = LipMacro2 params = DefaultLipTrick }\n"
	"]\n"
	"desktop_th3_r_InvertExtras = [\n"
	"{ Trigger = { TripleInOrder , a = left , b = left , Triangle , 500 } Trick_OneFootInvert }\n"
	"{ Trigger = { TripleInOrder , a = right , b = right , Triangle , 500 } Trick_MuteInvert }\n"
	"{ Trigger = { TripleInOrder , left , right , Triangle , 500 } Trick_GymnastPlant }\n"
	"{ Trigger = { TripleInOrder , right , left , Triangle , 500 } Trick_Invert }\n"
	"]\n";

// Pro Skater 1 career: THPS1's own tricks (PS1 exe SLUS_008.60, see
// /mnt/project-files/thps1/tricks.md): its flip and grab slots with each
// skater style's three own flips (desktop_th1_r_AirTricks0-4), nollie (up then
// X), fastplant (up up X), handplant (up + grind at a lip) and its seven grinds
// picked by the pad like the exe does. Handed to the trick system by
// desktop_rules_tricks (Code/Sk/Modules/Skate/desktop_rules.cpp).
static const char *s_th1_rules =
	"desktop_th1_r_GroundTricks = [\n"
	"{ Trigger = { PressAndRelease , up , X , 300 } scr = desktop_th1_Nollie }\n"
	"]\n"
	"desktop_th1_r_JumpTricks = [\n"
	"{ Trigger = { TapTwiceRelease , up , X , 500 } scr = Boneless params = { name = \"Fastplant\" Anim = Fastplant score = 250 } }\n"
	"]\n"
	"desktop_th1_r_LipTricks = [\n"
	"{ Trigger = { Press , up , 1000 } scr = LipMacro2 params = desktop_th1_Handplant }\n"
	"{ Trigger = { Press , Triangle , 1000 } scr = LipMacro2 params = desktop_th1_Handplant }\n"
	"]\n"
	"desktop_th1_Handplant = { name = \"Handplant\" score = 1000 initanim = MuteInvert_init Anim = MuteInvert_range OutAnim = MuteInvert_out NoOllie BoardRotate }\n"
	"script desktop_th1_Nollie\n"
	"StopBalanceTrick\n"
	"ClearTrickQueue\n"
	"ClearEventBuffer buttons = Dpad OlderThan = TRICK_PRELOAD_TIME\n"
	"SetTrickName \"Nollie\"\n"
	"SetTrickScore 200\n"
	"display Deferred\n"
	"Jump\n"
	"InAirExceptions\n"
	"Vibrate actuator = 1 percent = 80 duration = 0.05\n"
	"NollieOn\n"
	"PlayAnim Anim = Nollie Blendperiod = 0.1\n"
	"BailOff\n"
	"WaitAnimWhilstChecking\n"
	"Goto AirBorne\n"
	"endscript\n"
	"desktop_th1_r_AirTricks0 = [\n"
	"{ Trigger = { AirTrickLogic , Square , UpLeft , 500 } scr = FlipGrabBlend params = { name = \"Kickflip to Indy\" score = 500 Anim1 = KickFlipBlendFS Anim2 = Indy } }\n"
	"{ Trigger = { AirTrickLogic , Square , UpRight , 500 } scr = FlipTrick params = { name = \"Finger Flip\" score = 500 Anim = FingerFlipVert Trickslack = 25 Speed = 1.1 } }\n"
	"{ Trigger = { AirTrickLogic , Square , DownLeft , 500 } scr = FlipTrick params = { name = \"Varial\" score = 800 Anim = VarialKickflip BoardRotate Nollie = NollieVarialKickflip } }\n"
	"{ Trigger = { AirTrickLogic , Square , DownRight , 500 } scr = FlipTrick params = { name = \"Front Foot Impossible\" score = 600 Anim = FrontFootImposs Trickslack = 25 Speed = 1 } }\n"
	"{ Trigger = { AirTrickLogic , Square , up , 500 } scr = FlipTrick params = { name = \"360 Shove It\" score = 250 Anim = _360ShoveIt Nollie = NollieBS360ShoveIt BoardRotate } }\n"
	"{ Trigger = { AirTrickLogic , Square , down , 500 } scr = FlipTrick params = { name = \"Impossible\" score = 250 Anim = Impossible Nollie = NollieImpossible } }\n"
	"{ Trigger = { AirTrickLogic , Square , left , 500 } scr = FlipTrick params = { name = \"Kickflip\" score = 100 Anim = Kickflip Nollie = NollieKickflip } }\n"
	"{ Trigger = { AirTrickLogic , Square , right , 500 } scr = FlipTrick params = { name = \"Heelflip\" score = 100 Anim = Heelflip Nollie = NollieHeelflip } }\n"
	"{ Trigger = { AirTrickLogic , Circle , UpLeft , 500 } scr = GrabTrick params = { name = \"Madonna\" score = 500 Tweaktrick = GRABTWEAK_EXTRALARGE Anim = Madonna idle = Madonna_Idle WaitPercent = 70 } }\n"
	"{ Trigger = { AirTrickLogic , Circle , UpRight , 500 } scr = GrabTrick params = { name = \"Rocket Air\" score = 350 Anim = RocketAir idle = RocketAir_Idle } }\n"
	"{ Trigger = { AirTrickLogic , Circle , DownLeft , 500 } scr = GrabTrick params = { name = \"Stalefish\" score = 300 Anim = Stalefish idle = Stalefish_Idle } }\n"
	"{ Trigger = { AirTrickLogic , Circle , DownRight , 500 } scr = GrabTrick params = { name = \"Benihana\" score = 400 Anim = Benihana idle = Benihana_Idle OutAnim = Benihana_Out ForceInit } }\n"
	"{ Trigger = { AirTrickLogic , Circle , up , 500 } scr = GrabTrick params = { name = \"Japan Air\" score = 350 Anim = JapanAir idle = JapanAir_Idle } }\n"
	"{ Trigger = { AirTrickLogic , Circle , down , 500 } scr = GrabTrick params = { name = \"Tailgrab\" score = 300 Anim = Tailgrab idle = Tailgrab_Idle } }\n"
	"{ Trigger = { AirTrickLogic , Circle , left , 500 } scr = GrabTrick params = { name = \"Method\" score = 300 Anim = Method idle = Method_Idle } }\n"
	"{ Trigger = { AirTrickLogic , Circle , right , 500 } scr = GrabTrick params = { name = \"Indy Nosebone\" score = 300 Anim = Nosebone idle = Nosebone_Idle } }\n"
	"]\n"
	"desktop_th1_r_AirTricks1 = [\n"
	"{ Trigger = { AirTrickLogic , Square , UpLeft , 500 } scr = FlipGrabBlend params = { name = \"Kickflip to Indy\" score = 500 Anim1 = KickFlipBlendFS Anim2 = Indy } }\n"
	"{ Trigger = { AirTrickLogic , Square , UpRight , 500 } scr = FlipTrick params = { name = \"Hardflip\" score = 300 Anim = Hardflip BoardRotate Nollie = NollieHardflip } }\n"
	"{ Trigger = { AirTrickLogic , Square , DownLeft , 500 } scr = FlipTrick params = { name = \"Sex Change\" score = 500 Anim = _180Varial BoardRotate Speed = 1.15 Trickslack = 25 } }\n"
	"{ Trigger = { AirTrickLogic , Square , DownRight , 500 } scr = FlipTrick params = { name = \"360 Flip\" score = 300 Anim = _360Flip Nollie = Nollie360Flip } }\n"
	"{ Trigger = { AirTrickLogic , Square , up , 500 } scr = FlipTrick params = { name = \"360 Shove It\" score = 250 Anim = _360ShoveIt Nollie = NollieBS360ShoveIt BoardRotate } }\n"
	"{ Trigger = { AirTrickLogic , Square , down , 500 } scr = FlipTrick params = { name = \"Impossible\" score = 250 Anim = Impossible Nollie = NollieImpossible } }\n"
	"{ Trigger = { AirTrickLogic , Square , left , 500 } scr = FlipTrick params = { name = \"Kickflip\" score = 100 Anim = Kickflip Nollie = NollieKickflip } }\n"
	"{ Trigger = { AirTrickLogic , Square , right , 500 } scr = FlipTrick params = { name = \"Heelflip\" score = 100 Anim = Heelflip Nollie = NollieHeelflip } }\n"
	"{ Trigger = { AirTrickLogic , Circle , UpLeft , 500 } scr = GrabTrick params = { name = \"Madonna\" score = 500 Tweaktrick = GRABTWEAK_EXTRALARGE Anim = Madonna idle = Madonna_Idle WaitPercent = 70 } }\n"
	"{ Trigger = { AirTrickLogic , Circle , UpRight , 500 } scr = GrabTrick params = { name = \"Rocket Air\" score = 350 Anim = RocketAir idle = RocketAir_Idle } }\n"
	"{ Trigger = { AirTrickLogic , Circle , DownLeft , 500 } scr = GrabTrick params = { name = \"Stalefish\" score = 300 Anim = Stalefish idle = Stalefish_Idle } }\n"
	"{ Trigger = { AirTrickLogic , Circle , DownRight , 500 } scr = GrabTrick params = { name = \"Benihana\" score = 400 Anim = Benihana idle = Benihana_Idle OutAnim = Benihana_Out ForceInit } }\n"
	"{ Trigger = { AirTrickLogic , Circle , up , 500 } scr = GrabTrick params = { name = \"Japan Air\" score = 350 Anim = JapanAir idle = JapanAir_Idle } }\n"
	"{ Trigger = { AirTrickLogic , Circle , down , 500 } scr = GrabTrick params = { name = \"Tailgrab\" score = 300 Anim = Tailgrab idle = Tailgrab_Idle } }\n"
	"{ Trigger = { AirTrickLogic , Circle , left , 500 } scr = GrabTrick params = { name = \"Method\" score = 300 Anim = Method idle = Method_Idle } }\n"
	"{ Trigger = { AirTrickLogic , Circle , right , 500 } scr = GrabTrick params = { name = \"Indy Nosebone\" score = 300 Anim = Nosebone idle = Nosebone_Idle } }\n"
	"]\n"
	"desktop_th1_r_AirTricks2 = [\n"
	"{ Trigger = { AirTrickLogic , Square , UpLeft , 500 } scr = FlipGrabBlend params = { name = \"Kickflip to Indy\" score = 500 Anim1 = KickFlipBlendFS Anim2 = Indy } }\n"
	"{ Trigger = { AirTrickLogic , Square , UpRight , 500 } scr = FlipTrick params = { name = \"Varial\" score = 800 Anim = VarialKickflip BoardRotate Nollie = NollieVarialKickflip } }\n"
	"{ Trigger = { AirTrickLogic , Square , DownLeft , 500 } scr = FlipTrick params = { name = \"Sex Change\" score = 500 Anim = _180Varial BoardRotate Speed = 1.15 Trickslack = 25 } }\n"
	"{ Trigger = { AirTrickLogic , Square , DownRight , 500 } scr = FlipTrick params = { name = \"Front Foot Impossible\" score = 600 Anim = FrontFootImposs Trickslack = 25 Speed = 1 } }\n"
	"{ Trigger = { AirTrickLogic , Square , up , 500 } scr = FlipTrick params = { name = \"360 Shove It\" score = 250 Anim = _360ShoveIt Nollie = NollieBS360ShoveIt BoardRotate } }\n"
	"{ Trigger = { AirTrickLogic , Square , down , 500 } scr = FlipTrick params = { name = \"Impossible\" score = 250 Anim = Impossible Nollie = NollieImpossible } }\n"
	"{ Trigger = { AirTrickLogic , Square , left , 500 } scr = FlipTrick params = { name = \"Kickflip\" score = 100 Anim = Kickflip Nollie = NollieKickflip } }\n"
	"{ Trigger = { AirTrickLogic , Square , right , 500 } scr = FlipTrick params = { name = \"Heelflip\" score = 100 Anim = Heelflip Nollie = NollieHeelflip } }\n"
	"{ Trigger = { AirTrickLogic , Circle , UpLeft , 500 } scr = GrabTrick params = { name = \"Madonna\" score = 500 Tweaktrick = GRABTWEAK_EXTRALARGE Anim = Madonna idle = Madonna_Idle WaitPercent = 70 } }\n"
	"{ Trigger = { AirTrickLogic , Circle , UpRight , 500 } scr = GrabTrick params = { name = \"Rocket Air\" score = 350 Anim = RocketAir idle = RocketAir_Idle } }\n"
	"{ Trigger = { AirTrickLogic , Circle , DownLeft , 500 } scr = GrabTrick params = { name = \"Stalefish\" score = 300 Anim = Stalefish idle = Stalefish_Idle } }\n"
	"{ Trigger = { AirTrickLogic , Circle , DownRight , 500 } scr = GrabTrick params = { name = \"Benihana\" score = 400 Anim = Benihana idle = Benihana_Idle OutAnim = Benihana_Out ForceInit } }\n"
	"{ Trigger = { AirTrickLogic , Circle , up , 500 } scr = GrabTrick params = { name = \"Japan Air\" score = 350 Anim = JapanAir idle = JapanAir_Idle } }\n"
	"{ Trigger = { AirTrickLogic , Circle , down , 500 } scr = GrabTrick params = { name = \"Tailgrab\" score = 300 Anim = Tailgrab idle = Tailgrab_Idle } }\n"
	"{ Trigger = { AirTrickLogic , Circle , left , 500 } scr = GrabTrick params = { name = \"Method\" score = 300 Anim = Method idle = Method_Idle } }\n"
	"{ Trigger = { AirTrickLogic , Circle , right , 500 } scr = GrabTrick params = { name = \"Indy Nosebone\" score = 300 Anim = Nosebone idle = Nosebone_Idle } }\n"
	"]\n"
	"desktop_th1_r_AirTricks3 = [\n"
	"{ Trigger = { AirTrickLogic , Square , UpLeft , 500 } scr = FlipGrabBlend params = { name = \"Kickflip to Indy\" score = 500 Anim1 = KickFlipBlendFS Anim2 = Indy } }\n"
	"{ Trigger = { AirTrickLogic , Square , UpRight , 500 } scr = FlipTrick params = { name = \"Finger Flip\" score = 500 Anim = FingerFlipVert Trickslack = 25 Speed = 1.1 } }\n"
	"{ Trigger = { AirTrickLogic , Square , DownLeft , 500 } scr = FlipTrick params = { name = \"Varial\" score = 800 Anim = VarialKickflip BoardRotate Nollie = NollieVarialKickflip } }\n"
	"{ Trigger = { AirTrickLogic , Square , DownRight , 500 } scr = FlipTrick params = { name = \"360 Flip\" score = 300 Anim = _360Flip Nollie = Nollie360Flip } }\n"
	"{ Trigger = { AirTrickLogic , Square , up , 500 } scr = FlipTrick params = { name = \"360 Shove It\" score = 250 Anim = _360ShoveIt Nollie = NollieBS360ShoveIt BoardRotate } }\n"
	"{ Trigger = { AirTrickLogic , Square , down , 500 } scr = FlipTrick params = { name = \"Impossible\" score = 250 Anim = Impossible Nollie = NollieImpossible } }\n"
	"{ Trigger = { AirTrickLogic , Square , left , 500 } scr = FlipTrick params = { name = \"Kickflip\" score = 100 Anim = Kickflip Nollie = NollieKickflip } }\n"
	"{ Trigger = { AirTrickLogic , Square , right , 500 } scr = FlipTrick params = { name = \"Heelflip\" score = 100 Anim = Heelflip Nollie = NollieHeelflip } }\n"
	"{ Trigger = { AirTrickLogic , Circle , UpLeft , 500 } scr = GrabTrick params = { name = \"Madonna\" score = 500 Tweaktrick = GRABTWEAK_EXTRALARGE Anim = Madonna idle = Madonna_Idle WaitPercent = 70 } }\n"
	"{ Trigger = { AirTrickLogic , Circle , UpRight , 500 } scr = GrabTrick params = { name = \"Rocket Air\" score = 350 Anim = RocketAir idle = RocketAir_Idle } }\n"
	"{ Trigger = { AirTrickLogic , Circle , DownLeft , 500 } scr = GrabTrick params = { name = \"Stalefish\" score = 300 Anim = Stalefish idle = Stalefish_Idle } }\n"
	"{ Trigger = { AirTrickLogic , Circle , DownRight , 500 } scr = GrabTrick params = { name = \"Benihana\" score = 400 Anim = Benihana idle = Benihana_Idle OutAnim = Benihana_Out ForceInit } }\n"
	"{ Trigger = { AirTrickLogic , Circle , up , 500 } scr = GrabTrick params = { name = \"Japan Air\" score = 350 Anim = JapanAir idle = JapanAir_Idle } }\n"
	"{ Trigger = { AirTrickLogic , Circle , down , 500 } scr = GrabTrick params = { name = \"Tailgrab\" score = 300 Anim = Tailgrab idle = Tailgrab_Idle } }\n"
	"{ Trigger = { AirTrickLogic , Circle , left , 500 } scr = GrabTrick params = { name = \"Method\" score = 300 Anim = Method idle = Method_Idle } }\n"
	"{ Trigger = { AirTrickLogic , Circle , right , 500 } scr = GrabTrick params = { name = \"Indy Nosebone\" score = 300 Anim = Nosebone idle = Nosebone_Idle } }\n"
	"]\n"
	"desktop_th1_r_AirTricks4 = [\n"
	"{ Trigger = { AirTrickLogic , Square , UpLeft , 500 } scr = FlipGrabBlend params = { name = \"Kickflip to Indy\" score = 500 Anim1 = KickFlipBlendFS Anim2 = Indy } }\n"
	"{ Trigger = { AirTrickLogic , Square , UpRight , 500 } scr = FlipTrick params = { name = \"Finger Flip\" score = 500 Anim = FingerFlipVert Trickslack = 25 Speed = 1.1 } }\n"
	"{ Trigger = { AirTrickLogic , Square , DownLeft , 500 } scr = FlipTrick params = { name = \"Varial\" score = 800 Anim = VarialKickflip BoardRotate Nollie = NollieVarialKickflip } }\n"
	"{ Trigger = { AirTrickLogic , Square , DownRight , 500 } scr = FlipTrick params = { name = \"360 Flip\" score = 300 Anim = _360Flip Nollie = Nollie360Flip } }\n"
	"{ Trigger = { AirTrickLogic , Square , up , 500 } scr = FlipTrick params = { name = \"360 Shove It\" score = 250 Anim = _360ShoveIt Nollie = NollieBS360ShoveIt BoardRotate } }\n"
	"{ Trigger = { AirTrickLogic , Square , down , 500 } scr = FlipTrick params = { name = \"Impossible\" score = 250 Anim = Impossible Nollie = NollieImpossible } }\n"
	"{ Trigger = { AirTrickLogic , Square , left , 500 } scr = FlipTrick params = { name = \"Kickflip\" score = 100 Anim = Kickflip Nollie = NollieKickflip } }\n"
	"{ Trigger = { AirTrickLogic , Square , right , 500 } scr = FlipTrick params = { name = \"Heelflip\" score = 100 Anim = Heelflip Nollie = NollieHeelflip } }\n"
	"{ Trigger = { AirTrickLogic , Circle , UpLeft , 500 } scr = GrabTrick params = { name = \"Madonna\" score = 500 Tweaktrick = GRABTWEAK_EXTRALARGE Anim = Madonna idle = Madonna_Idle WaitPercent = 70 } }\n"
	"{ Trigger = { AirTrickLogic , Circle , UpRight , 500 } scr = GrabTrick params = { name = \"Rocket Air\" score = 350 Anim = RocketAir idle = RocketAir_Idle } }\n"
	"{ Trigger = { AirTrickLogic , Circle , DownLeft , 500 } scr = GrabTrick params = { name = \"Stalefish\" score = 300 Anim = Stalefish idle = Stalefish_Idle } }\n"
	"{ Trigger = { AirTrickLogic , Circle , DownRight , 500 } scr = GrabTrick params = { name = \"Benihana\" score = 400 Anim = Benihana idle = Benihana_Idle OutAnim = Benihana_Out ForceInit } }\n"
	"{ Trigger = { AirTrickLogic , Circle , up , 500 } scr = GrabTrick params = { name = \"Japan Air\" score = 350 Anim = JapanAir idle = JapanAir_Idle } }\n"
	"{ Trigger = { AirTrickLogic , Circle , down , 500 } scr = GrabTrick params = { name = \"Tailgrab\" score = 300 Anim = Tailgrab idle = Tailgrab_Idle } }\n"
	"{ Trigger = { AirTrickLogic , Circle , left , 500 } scr = GrabTrick params = { name = \"Method\" score = 300 Anim = Method idle = Method_Idle } }\n"
	"{ Trigger = { AirTrickLogic , Circle , right , 500 } scr = GrabTrick params = { name = \"Indy Nosebone\" score = 300 Anim = Nosebone idle = Nosebone_Idle } }\n"
	"]\n"
	"desktop_th1_r_GrindTrickList = [\n"
	"[ desktop_th1_Trick_Boardslide_BS desktop_th1_Trick_Lipslide_FS desktop_th1_Trick_5050_BS desktop_th1_Trick_5050_FS desktop_th1_Trick_Lipslide_BS desktop_th1_Trick_Boardslide_FS desktop_th1_Trick_5050_FS_180 desktop_th1_Trick_5050_BS_180 desktop_th1_Trick_Lipslide_FS desktop_th1_Trick_Boardslide_BS desktop_th1_Trick_5050_FS desktop_th1_Trick_5050_BS desktop_th1_Trick_Boardslide_FS desktop_th1_Trick_Lipslide_BS desktop_th1_Trick_5050_FS_180 desktop_th1_Trick_5050_BS_180 ]\n"
	"[ desktop_th1_Trick_Boardslide_BS desktop_th1_Trick_Lipslide_FS desktop_th1_Trick_Nosegrind_BS desktop_th1_Trick_Nosegrind_FS desktop_th1_Trick_Lipslide_BS desktop_th1_Trick_Boardslide_FS desktop_th1_Trick_NoseGrind_BS_180 desktop_th1_Trick_NoseGrind_FS_180 desktop_th1_Trick_Lipslide_FS desktop_th1_Trick_Boardslide_BS desktop_th1_Trick_Nosegrind_FS desktop_th1_Trick_Nosegrind_BS desktop_th1_Trick_Boardslide_FS desktop_th1_Trick_Lipslide_BS desktop_th1_Trick_NoseGrind_FS_180 desktop_th1_Trick_NoseGrind_BS_180 ]\n"
	"[ desktop_th1_Trick_Boardslide_BS desktop_th1_Trick_Lipslide_FS desktop_th1_Trick_5_0_BS desktop_th1_Trick_5_0_FS desktop_th1_Trick_Lipslide_BS desktop_th1_Trick_Boardslide_FS desktop_th1_Trick_5_0_BS_180 desktop_th1_Trick_5_0_FS_180 desktop_th1_Trick_Lipslide_FS desktop_th1_Trick_Boardslide_BS desktop_th1_Trick_5_0_FS desktop_th1_Trick_5_0_BS desktop_th1_Trick_Boardslide_FS desktop_th1_Trick_Lipslide_BS desktop_th1_Trick_5_0_FS_180 desktop_th1_Trick_5_0_BS_180 ]\n"
	"[ desktop_th1_Trick_Boardslide_BS desktop_th1_Trick_Lipslide_FS desktop_th1_Trick_5050_BS desktop_th1_Trick_5050_FS desktop_th1_Trick_Lipslide_BS desktop_th1_Trick_Boardslide_FS desktop_th1_Trick_5050_FS_180 desktop_th1_Trick_5050_BS_180 desktop_th1_Trick_Lipslide_FS desktop_th1_Trick_Boardslide_BS desktop_th1_Trick_5050_FS desktop_th1_Trick_5050_BS desktop_th1_Trick_Boardslide_FS desktop_th1_Trick_Lipslide_BS desktop_th1_Trick_5050_FS_180 desktop_th1_Trick_5050_BS_180 ]\n"
	"[ desktop_th1_Trick_Boardslide_BS desktop_th1_Trick_Lipslide_FS desktop_th1_Trick_5050_BS desktop_th1_Trick_5050_FS desktop_th1_Trick_Lipslide_BS desktop_th1_Trick_Boardslide_FS desktop_th1_Trick_5050_FS_180 desktop_th1_Trick_5050_BS_180 desktop_th1_Trick_Lipslide_FS desktop_th1_Trick_Boardslide_BS desktop_th1_Trick_5050_FS desktop_th1_Trick_5050_BS desktop_th1_Trick_Boardslide_FS desktop_th1_Trick_Lipslide_BS desktop_th1_Trick_5050_FS_180 desktop_th1_Trick_5050_BS_180 ]\n"
	"[ desktop_th1_Trick_Boardslide_BS desktop_th1_Trick_Lipslide_FS desktop_th1_Trick_Crooked_BS desktop_th1_Trick_Crooked_FS desktop_th1_Trick_Lipslide_BS desktop_th1_Trick_Boardslide_FS desktop_th1_Trick_Crooked_BS_180 desktop_th1_Trick_Crooked_FS_180 desktop_th1_Trick_Lipslide_FS desktop_th1_Trick_Boardslide_BS desktop_th1_Trick_Crooked_FS desktop_th1_Trick_Crooked_BS desktop_th1_Trick_Boardslide_FS desktop_th1_Trick_Lipslide_BS desktop_th1_Trick_Crooked_FS_180 desktop_th1_Trick_Crooked_BS_180 ]\n"
	"[ desktop_th1_Trick_Boardslide_BS desktop_th1_Trick_Lipslide_FS desktop_th1_Trick_Crooked_BS desktop_th1_Trick_Crooked_FS desktop_th1_Trick_Lipslide_BS desktop_th1_Trick_Boardslide_FS desktop_th1_Trick_Crooked_BS_180 desktop_th1_Trick_Crooked_FS_180 desktop_th1_Trick_Lipslide_FS desktop_th1_Trick_Boardslide_BS desktop_th1_Trick_Crooked_FS desktop_th1_Trick_Crooked_BS desktop_th1_Trick_Boardslide_FS desktop_th1_Trick_Lipslide_BS desktop_th1_Trick_Crooked_FS_180 desktop_th1_Trick_Crooked_BS_180 ]\n"
	"[ desktop_th1_Trick_Boardslide_BS desktop_th1_Trick_Lipslide_FS desktop_th1_Trick_Smith_BS desktop_th1_Trick_Smith_FS desktop_th1_Trick_Lipslide_BS desktop_th1_Trick_Boardslide_FS desktop_th1_Trick_Smith_BS_180 desktop_th1_Trick_Smith_FS_180 desktop_th1_Trick_Lipslide_FS desktop_th1_Trick_Boardslide_BS desktop_th1_Trick_Smith_FS desktop_th1_Trick_Smith_BS desktop_th1_Trick_Boardslide_FS desktop_th1_Trick_Lipslide_BS desktop_th1_Trick_Smith_FS_180 desktop_th1_Trick_Smith_BS_180 ]\n"
	"[ desktop_th1_Trick_Boardslide_BS desktop_th1_Trick_Lipslide_FS desktop_th1_Trick_Smith_BS desktop_th1_Trick_Smith_FS desktop_th1_Trick_Lipslide_BS desktop_th1_Trick_Boardslide_FS desktop_th1_Trick_Smith_BS_180 desktop_th1_Trick_Smith_FS_180 desktop_th1_Trick_Lipslide_FS desktop_th1_Trick_Boardslide_BS desktop_th1_Trick_Smith_FS desktop_th1_Trick_Smith_BS desktop_th1_Trick_Boardslide_FS desktop_th1_Trick_Lipslide_BS desktop_th1_Trick_Smith_FS_180 desktop_th1_Trick_Smith_BS_180 ]\n"
	"]\n"
	"script desktop_th1_Trick_Boardslide_BS name = \"BS Boardslide\"\n"
	"grind { name = <name> score = 100 GrindTweak = 14 initanim = Init_BSBoardslide Anim = BSBoardslide_range OutAnim = BSBoardslide_Out type = Slide NoBlend = yes\n"
	"GrindBail = Nutter Extratricks = Extra_BS_Grinds IsExtra = <IsExtra> }\n"
	"endscript\n"
	"script desktop_th1_Trick_Lipslide_FS name = \"BS Boardslide\"\n"
	"grind { name = <name> score = 100 GrindTweak = 14 initanim = Init_BSBoardslide Anim = BSBoardslide_range OutAnim = BSBoardslide_Out type = Slide NoBlend = yes\n"
	"GrindBail = Nutter Extratricks = Extra_FS_Grinds IsExtra = <IsExtra> }\n"
	"endscript\n"
	"script desktop_th1_Trick_5050_BS name = \"50-50 Grind\"\n"
	"grind { name = <name> score = 100 initanim = Init_FiftyFifty Anim = FiftyFifty2_range Anim2 = FiftyFifty_range Anim3 = FiftyFifty3_range type = grind NoBlend = <NoBlend>\n"
	"GrindBail = FiftyFiftyFall Extratricks = Extra_BS_Grinds IsExtra = <IsExtra> }\n"
	"endscript\n"
	"script desktop_th1_Trick_5050_FS name = \"50-50 Grind\"\n"
	"grind { name = <name> score = 100 initanim = Init_FiftyFifty Anim = FiftyFifty2_range Anim2 = FiftyFifty_range Anim3 = FiftyFifty3_range type = grind NoBlend = <NoBlend>\n"
	"GrindBail = FiftyFiftyFall Extratricks = Extra_FS_Grinds IsExtra = <IsExtra> }\n"
	"endscript\n"
	"script desktop_th1_Trick_Lipslide_BS name = \"FS Boardslide\"\n"
	"Rotate\n"
	"grind { name = <name> score = 100 GrindTweak = 14 initanim = Init_FSBoardslide Anim = FSBoardslide_range OutAnim = FSBoardslide_Out type = Slide NoBlend = yes\n"
	"GrindBail = Nutter Extratricks = Extra_BS_Grinds IsExtra = <IsExtra> }\n"
	"endscript\n"
	"script desktop_th1_Trick_Boardslide_FS name = \"FS Boardslide\"\n"
	"Rotate\n"
	"grind { name = <name> score = 100 GrindTweak = 14 initanim = Init_FSBoardslide Anim = FSBoardslide_range OutAnim = FSBoardslide_Out type = Slide NoBlend = yes\n"
	"GrindBail = Nutter Extratricks = Extra_FS_Grinds IsExtra = <IsExtra> }\n"
	"endscript\n"
	"script desktop_th1_Trick_5050_FS_180\n"
	"FlipAndRotate\n"
	"BoardRotateAfter\n"
	"Goto desktop_th1_Trick_5050_FS params = { NoBlend = yes }\n"
	"endscript\n"
	"script desktop_th1_Trick_5050_BS_180\n"
	"FlipAndRotate\n"
	"BoardRotateAfter\n"
	"Goto desktop_th1_Trick_5050_BS params = { NoBlend = yes }\n"
	"endscript\n"
	"script desktop_th1_Trick_Nosegrind_BS name = \"Nosegrind\"\n"
	"grind { name = <name> score = 125 initanim = Init_Nosegrind InitSpeed = 1.5 Anim = Nosegrind_range type = grind Nollie = yes NoBlend = <NoBlend>\n"
	"GrindBail = FiftyFiftyFall Extratricks = Extra_BS_Grinds IsExtra = <IsExtra> }\n"
	"endscript\n"
	"script desktop_th1_Trick_Nosegrind_FS name = \"Nosegrind\"\n"
	"grind { name = <name> score = 125 initanim = Init_Nosegrind InitSpeed = 1.5 Anim = Nosegrind_range type = grind Nollie = yes NoBlend = <NoBlend>\n"
	"GrindBail = FiftyFiftyFall Extratricks = Extra_FS_Grinds IsExtra = <IsExtra> }\n"
	"endscript\n"
	"script desktop_th1_Trick_5_0_FS name = \"5-0 Grind\"\n"
	"grind { name = <name> score = 125 initanim = Init_Tailgrind InitSpeed = 1.5 Anim = Tailgrind_range type = grind NoBlend = <NoBlend>\n"
	"GrindBail = FiftyFiftyFall Extratricks = Extra_FS_Grinds IsExtra = <IsExtra> }\n"
	"endscript\n"
	"script desktop_th1_Trick_NoseGrind_BS_180\n"
	"FlipAndRotate\n"
	"BoardRotateAfter\n"
	"Goto desktop_th1_Trick_5_0_FS params = { NoBlend = yes }\n"
	"endscript\n"
	"script desktop_th1_Trick_5_0_BS name = \"5-0 Grind\"\n"
	"grind { name = <name> score = 125 initanim = Init_Tailgrind InitSpeed = 1.5 Anim = Tailgrind_range type = grind NoBlend = <NoBlend>\n"
	"GrindBail = FiftyFiftyFall Extratricks = Extra_BS_Grinds IsExtra = <IsExtra> }\n"
	"endscript\n"
	"script desktop_th1_Trick_NoseGrind_FS_180\n"
	"FlipAndRotate\n"
	"BoardRotateAfter\n"
	"Goto desktop_th1_Trick_5_0_BS params = { NoBlend = yes }\n"
	"endscript\n"
	"script desktop_th1_Trick_5_0_BS_180\n"
	"FlipAndRotate\n"
	"BoardRotateAfter\n"
	"Goto desktop_th1_Trick_Nosegrind_BS params = { NoBlend = yes }\n"
	"endscript\n"
	"script desktop_th1_Trick_5_0_FS_180\n"
	"FlipAndRotate\n"
	"BoardRotateAfter\n"
	"Goto desktop_th1_Trick_Nosegrind_BS params = { NoBlend = yes }\n"
	"endscript\n"
	"script desktop_th1_Trick_Crooked_BS name = \"Crooked Grind\"\n"
	"grind { name = <name> score = 150 GrindTweak = 9 initanim = Init_BSCrooked InitSpeed = 1.5 Anim = BSCrooked_range type = grind Nollie = yes NoBlend = <NoBlend>\n"
	"GrindBail = FiftyFiftyFall Extratricks = Extra_BS_Grinds IsExtra = <IsExtra> }\n"
	"endscript\n"
	"script desktop_th1_Trick_Crooked_FS name = \"Crooked Grind\"\n"
	"grind { name = <name> score = 150 GrindTweak = 9 initanim = Init_FSCrooked InitSpeed = 1.5 Anim = FSCrooked_range type = grind Nollie = yes NoBlend = <NoBlend>\n"
	"GrindBail = FiftyFiftyFall Extratricks = Extra_FS_Grinds IsExtra = <IsExtra> }\n"
	"endscript\n"
	"script desktop_th1_Trick_Crooked_BS_180\n"
	"FlipAndRotate\n"
	"BoardRotateAfter\n"
	"Goto desktop_th1_Trick_Crooked_FS params = { NoBlend = yes }\n"
	"endscript\n"
	"script desktop_th1_Trick_Crooked_FS_180\n"
	"if backwards\n"
	"endif\n"
	"FlipAndRotate\n"
	"BoardRotateAfter\n"
	"Goto desktop_th1_Trick_Crooked_BS params = { NoBlend = yes }\n"
	"endscript\n"
	"script desktop_th1_Trick_Smith_BS name = \"Smith Grind\"\n"
	"grind { name = <name> score = 150 GrindTweak = 9 initanim = Init_BSSmith InitSpeed = 1.5 Anim = BSSmith_range type = grind NoBlend = <NoBlend>\n"
	"GrindBail = Nutter Extratricks = Extra_BS_Grinds IsExtra = <IsExtra> }\n"
	"endscript\n"
	"script desktop_th1_Trick_Smith_FS name = \"Smith Grind\"\n"
	"grind { name = <name> score = 150 GrindTweak = 9 initanim = Init_FSSmith InitSpeed = 1.5 Anim = FSSmith_range type = grind NoBlend = <NoBlend>\n"
	"GrindBail = Nutter Extratricks = Extra_FS_Grinds IsExtra = <IsExtra> }\n"
	"endscript\n"
	"script desktop_th1_Trick_Smith_BS_180\n"
	"FlipAndRotate\n"
	"Goto desktop_th1_Trick_Smith_FS params = { NoBlend = yes }\n"
	"endscript\n"
	"script desktop_th1_Trick_Smith_FS_180\n"
	"FlipAndRotate\n"
	"Goto desktop_th1_Trick_Smith_BS params = { NoBlend = yes }\n"
	"endscript\n";

// Demented's own scripts (appended to gamemenu.qb).
static const char *s_demented_scripts =
	// story start (not Demented): Intro_01 now plays after the pre-CAS menu, then this
	"script desktop_intro_2\n"
	"killskatercamanim all\n"
	"unpausegame\n"
	"PlayCutscene name = \"cutscenes\\Intro_02.cut\" exitScript = end_intro_2 dont_unload_anims\n"
	"endscript\n"
	// the modifiers menu, laid out like the difficulty menu
	"script desktop_demented_menu focus = 0\n"
	"dialog_box_exit\n"
	"make_new_menu { pos = (120,100) internal_just = [ center center ] menu_id = career_dif_menu vmenu_id = career_dif_vmenu menu_title = \"\" helper_text = generic_helper_text }\n"
	"FormatText ChecksumName = title_icon \"%i_career_ops\" i = ( THEME_PREFIXES [ current_theme_prefix ] )\n"
	"build_theme_sub_title title_icon = <title_icon> title = \"DEMENTED\"\n"
	"build_top_and_bottom_blocks\n"
	"make_mainmenu_3d_plane model = \"mainmenu_bg\\mainmenu_bg.mdl\" pos = (360,217) scale = (1.25,1.25)\n"
	"CreateScreenElement { Type = SpriteElement parent = current_menu_anchor id = mm_building texture = mm_building just = [ left top ] pos = (0,62) scale = (1.2,1.25) z_priority = -3 alpha = 1 }\n"
	"make_mainmenu_clouds\n"
	"kill_start_key_binding\n"
	"SetScreenElementProps { id = career_dif_vmenu event_handlers = [ { pad_back generic_menu_pad_back params = { callback = career_options_menu_exit new_menu_script = create_career_difficulty_menu } } ] }\n"
	"DesktopDementedText\n"
	// Marcus: the list ran off the screen; the 7 modifiers have their own page
	"make_main_menu_item { text = \"Modifiers\" pad_choose_script = career_options_menu_exit pad_choose_params = { new_menu_script = desktop_demented_mods focus = 0 } }\n"
	"make_main_menu_item { text = \"Randomizers\" pad_choose_script = career_options_menu_exit pad_choose_params = { new_menu_script = desktop_demented_rando focus = 0 } }\n"
	// seeds (Marcus's pick): type a code, or RANDOM. Countdown is always on;
	// no Daily Run or SURPRISE ME! (Marcus 2026-11-10). Randomizers back 2026-11-14
	"make_main_menu_item { text = <seed_text> pad_choose_script = career_options_menu_exit pad_choose_params = { new_menu_script = desktop_demented_seed_kb } }\n"
	"make_main_menu_item { text = \"Start Run\" pad_choose_script = desktop_demented_start }\n"
	"FireEvent Type = focus target = current_menu_anchor\n"
	"if NOT ( <focus> = 0 )\n"
	"change disable_menu_sounds = 1\n"
	"begin\n"
	"FireEvent Type = pad_down target = current_menu\n"
	"repeat <focus>\n"
	"change disable_menu_sounds = 0\n"
	"endif\n"
	"endscript\n"
	"script desktop_demented_mods focus = 0\n"
	"dialog_box_exit\n"
	"make_new_menu { pos = (120,100) internal_just = [ center center ] menu_id = career_dif_menu vmenu_id = career_dif_vmenu menu_title = \"\" helper_text = generic_helper_text }\n"
	"FormatText ChecksumName = title_icon \"%i_career_ops\" i = ( THEME_PREFIXES [ current_theme_prefix ] )\n"
	"build_theme_sub_title title_icon = <title_icon> title = \"MODIFIERS\"\n"
	"build_top_and_bottom_blocks\n"
	"make_mainmenu_3d_plane model = \"mainmenu_bg\\mainmenu_bg.mdl\" pos = (360,217) scale = (1.25,1.25)\n"
	"CreateScreenElement { Type = SpriteElement parent = current_menu_anchor id = mm_building texture = mm_building just = [ left top ] pos = (0,62) scale = (1.2,1.25) z_priority = -3 alpha = 1 }\n"
	"make_mainmenu_clouds\n"
	"kill_start_key_binding\n"
	"SetScreenElementProps { id = career_dif_vmenu event_handlers = [ { pad_back generic_menu_pad_back params = { callback = career_options_menu_exit new_menu_script = desktop_demented_menu focus = 0 } } ] }\n"
	"DesktopDementedText\n"
	"make_main_menu_item { text = <text0> id = desktop_mod_0 pad_choose_script = desktop_demented_flip pad_choose_params = { i = 0 focus = 0 } focus_script = desktop_tog_focus unfocus_script = desktop_tog_unfocus }\n"
	"desktop_tog_color id = desktop_mod_0\n"
	"make_main_menu_item { text = <text4> id = desktop_mod_4 pad_choose_script = desktop_demented_flip pad_choose_params = { i = 4 focus = 1 } focus_script = desktop_tog_focus unfocus_script = desktop_tog_unfocus }\n"
	"desktop_tog_color id = desktop_mod_4\n"
	"make_main_menu_item { text = <text1> id = desktop_mod_1 pad_choose_script = desktop_demented_flip pad_choose_params = { i = 1 focus = 2 } focus_script = desktop_tog_focus unfocus_script = desktop_tog_unfocus }\n"
	"desktop_tog_color id = desktop_mod_1\n"
	"make_main_menu_item { text = <text6> id = desktop_mod_6 pad_choose_script = desktop_demented_flip pad_choose_params = { i = 6 focus = 3 } focus_script = desktop_tog_focus unfocus_script = desktop_tog_unfocus }\n"
	"desktop_tog_color id = desktop_mod_6\n"
	"make_main_menu_item { text = \"Done\" pad_choose_script = career_options_menu_exit pad_choose_params = { new_menu_script = desktop_demented_menu focus = 0 } }\n"
	"FireEvent Type = focus target = current_menu_anchor\n"
	"if NOT ( <focus> = 0 )\n"
	"change disable_menu_sounds = 1\n"
	"begin\n"
	"FireEvent Type = pad_down target = current_menu\n"
	"repeat <focus>\n"
	"change disable_menu_sounds = 0\n"
	"endif\n"
	"endscript\n"
	"script desktop_demented_rando focus = 0\n"
	"dialog_box_exit\n"
	"make_new_menu { pos = (120,100) internal_just = [ center center ] menu_id = career_dif_menu vmenu_id = career_dif_vmenu menu_title = \"\" helper_text = generic_helper_text }\n"
	"FormatText ChecksumName = title_icon \"%i_career_ops\" i = ( THEME_PREFIXES [ current_theme_prefix ] )\n"
	"build_theme_sub_title title_icon = <title_icon> title = \"RANDOMIZERS\"\n"
	"build_top_and_bottom_blocks\n"
	"make_mainmenu_3d_plane model = \"mainmenu_bg\\mainmenu_bg.mdl\" pos = (360,217) scale = (1.25,1.25)\n"
	"CreateScreenElement { Type = SpriteElement parent = current_menu_anchor id = mm_building texture = mm_building just = [ left top ] pos = (0,62) scale = (1.2,1.25) z_priority = -3 alpha = 1 }\n"
	"make_mainmenu_clouds\n"
	"kill_start_key_binding\n"
	"SetScreenElementProps { id = career_dif_vmenu event_handlers = [ { pad_back generic_menu_pad_back params = { callback = career_options_menu_exit new_menu_script = desktop_demented_menu focus = 1 } } ] }\n"
	"DesktopDementedText\n"
	"make_main_menu_item { text = <text9> id = desktop_mod_9 pad_choose_script = desktop_demented_flip_rando pad_choose_params = { i = 9 focus = 0 } focus_script = desktop_tog_focus unfocus_script = desktop_tog_unfocus }\n"
	"desktop_tog_color id = desktop_mod_9\n"
	"make_main_menu_item { text = <text7> id = desktop_mod_7 pad_choose_script = desktop_demented_flip_rando pad_choose_params = { i = 7 focus = 1 } focus_script = desktop_tog_focus unfocus_script = desktop_tog_unfocus }\n"
	"desktop_tog_color id = desktop_mod_7\n"
	"make_main_menu_item { text = \"Done\" pad_choose_script = career_options_menu_exit pad_choose_params = { new_menu_script = desktop_demented_menu focus = 1 } }\n"
	"FireEvent Type = focus target = current_menu_anchor\n"
	"if NOT ( <focus> = 0 )\n"
	"change disable_menu_sounds = 1\n"
	"begin\n"
	"FireEvent Type = pad_down target = current_menu\n"
	"repeat <focus>\n"
	"change disable_menu_sounds = 0\n"
	"endif\n"
	"endscript\n"
	// THUG2-style flips and rolls (trickcomponent.cpp spawns it on a double tap in
	// the air): the body goes round once in 0.8 s, 1000 points each (Marcus). Landing
	// too early is a bail (Land asks DesktopAirFlipBail); a rail, lip or wall ends it
	"script desktop_air_flip k = 0 name = \"Front Flip\"\n"
	"if ( <k> = 0 )\n"
	"RotateDisplay x Duration = 0.8 seconds StartAngle = 0 EndAngle = 360 SinePower = 2 RotationOffset = (0,30,0)\n"
	"endif\n"
	"if ( <k> = 1 )\n"
	"RotateDisplay x Duration = 0.8 seconds StartAngle = 0 EndAngle = -360 SinePower = 2 RotationOffset = (0,30,0)\n"
	"endif\n"
	"if ( <k> = 2 )\n"
	"RotateDisplay z Duration = 0.8 seconds StartAngle = 0 EndAngle = 360 SinePower = 2 RotationOffset = (0,30,0)\n"
	"endif\n"
	"if ( <k> = 3 )\n"
	"RotateDisplay z Duration = 0.8 seconds StartAngle = 0 EndAngle = -360 SinePower = 2 RotationOffset = (0,30,0)\n"
	"endif\n"
	// the points come from trickcomponent.cpp (no trick name of its own)
	"begin\n"
	"if NOT InAir\n"
	"CancelRotateDisplay\n"
	"return\n"
	"endif\n"
	"wait 1 gameframe\n"
	"repeat 42\n"
	"endscript\n"
	// on = the theme's colour, off = grey (Marcus), on the modifier pages
	"script desktop_tog_focus\n"
	"GetTags\n"
	"theme_item_focus <...>\n"
	"desktop_tog_color id = <id> focus\n"
	"endscript\n"
	"script desktop_tog_unfocus\n"
	"GetTags\n"
	"theme_item_unfocus <...>\n"
	"desktop_tog_color id = <id>\n"
	"endscript\n"
	"script desktop_tog_color\n"
	"if NOT ScreenElementExists id = { <id> child = 0 }\n"
	"return\n"
	"endif\n"
	"if DesktopDementedIsOn id = <id>\n"
	"FormatText ChecksumName = c \"%i_HIGHLIGHTED_TEXT_COLOR\" i = ( THEME_COLOR_PREFIXES [ current_theme_prefix ] )\n"
	"SetScreenElementProps id = { <id> child = 0 } rgba = <c>\n"
	"else\n"
	"if GotParam focus\n"
	"SetScreenElementProps id = { <id> child = 0 } rgba = [ 105 105 105 128 ]\n"
	"else\n"
	"SetScreenElementProps id = { <id> child = 0 } rgba = [ 55 55 55 100 ]\n"
	"endif\n"
	"endif\n"
	"endscript\n"
	// chapter 26 in Demented: a failed pro challenge, its menu back up (only it on it)
	"script desktop_demented_pro_retry\n"
	"if ScreenElementExists id = current_menu_anchor\n"
	"return\n"
	"endif\n"
	"kill_start_key_binding\n"
	"restore_skater_camera\n"
	"launch_chapter_menu\n"
	"endscript\n"
	"script desktop_demented_seed_kb\n"
	"DesktopDementedText\n"
	"create_onscreen_keyboard { allow_cancel = 1 keyboard_cancel_script = desktop_demented_seed_cancel keyboard_done_script = desktop_demented_seed_done keyboard_title = \"ENTER SEED\" text = <seed_str> min_length = 1 max_length = 16 }\n"
	"endscript\n"
	"script desktop_demented_seed_done\n"
	"GetTextElementString id = keyboard_current_string\n"
	"DesktopDementedSeed string = <string>\n"
	"destroy_onscreen_keyboard\n"
	"desktop_demented_menu focus = 2\n"
	"endscript\n"
	"script desktop_demented_seed_cancel\n"
	"destroy_onscreen_keyboard\n"
	"desktop_demented_menu focus = 2\n"
	"endscript\n"
	"script desktop_demented_start\n"
	"career_options_menu_exit new_menu_script = set_career_difficulty dif = 2 desktop_demented\n"
	"endscript\n"
	"script desktop_demented_flip_rando\n"
	"DesktopDementedToggle i = <i>\n"
	"career_options_menu_exit new_menu_script = desktop_demented_rando focus = <focus>\n"
	"endscript\n"
	"script desktop_demented_flip\n"
	"DesktopDementedToggle i = <i>\n"
	"career_options_menu_exit new_menu_script = desktop_demented_mods focus = <focus>\n"
	"endscript\n"
	// after the intro cutscene: the deal, then the second intro
	"script desktop_demented_roll\n"
	// no cheats in a run (their menu is hidden too)
	"UnSetGlobalFlag flag = CHEAT_ALWAYS_SPECIAL\n"
	"UnSetGlobalFlag flag = CHEAT_BIGHEAD\n"
	"UnSetGlobalFlag flag = CHEAT_COOL_SPECIAL_TRICKS\n"
	"UnSetGlobalFlag flag = CHEAT_DISCO\n"
	"UnSetGlobalFlag flag = CHEAT_FLAME\n"
	"UnSetGlobalFlag flag = CHEAT_GORILLA\n"
	"UnSetGlobalFlag flag = CHEAT_HOVERBOARD\n"
	"UnSetGlobalFlag flag = CHEAT_INLINE\n"
	"UnSetGlobalFlag flag = CHEAT_INVISIBLE\n"
	"UnSetGlobalFlag flag = CHEAT_KID\n"
	"UnSetGlobalFlag flag = CHEAT_MATRIX\n"
	"UnSetGlobalFlag flag = CHEAT_MOON\n"
	"UnSetGlobalFlag flag = CHEAT_PERFECT_MANUAL\n"
	"UnSetGlobalFlag flag = CHEAT_PERFECT_RAIL\n"
	"UnSetGlobalFlag flag = CHEAT_PERFECT_SKITCH\n"
	"UnSetGlobalFlag flag = CHEAT_SIM\n"
	"UnSetGlobalFlag flag = CHEAT_SLOMO\n"
	"UnSetGlobalFlag flag = CHEAT_STATS_13\n"
	"UnSetGlobalFlag flag = CHEAT_SUPER_BLOOD\n"
	"DesktopDementedDeal\n"
	"RefreshSkaterModel profile = 0 skater = 0\n"
	"endscript\n"
	"script desktop_demented_deal\n"
	"load_cas_textures_to_main_memory\n"
	"set_cas_cam wait_for_skater\n"
	"if DesktopDementedNeedsDeal\n"
	"desktop_demented_roll\n"
	"endif\n"
	"DesktopDementedDialogShown\n"
	// no debriefing box (Marcus): straight on, View Stats in the pause menu shows the deal
	"desktop_demented_go\n"
	"endscript\n"
	"script desktop_demented_go\n"
	"dialog_box_exit\n"
	"show_intro_2\n"
	"endscript\n"
	// View Stats: laid out like the game's own Game Progress screen
	"script desktop_demented_stats\n"
	"if ObjectExists id = current_menu_anchor\n"
	"DestroyScreenElement id = current_menu_anchor\n"
	"endif\n"
	"SetScreenElementLock id = root_window off\n"
	"CreateScreenElement { type = ContainerElement parent = root_window id = progress_anchor dims = (640,480) pos = (320,240) }\n"
	"AssignAlias id = progress_anchor alias = current_menu_anchor\n"
	"create_helper_text { helper_text_elements = [ { text = \"\\b7/\\b4 = Select\" } { text = \"\\m1 = Back\" } ] }\n"
	"kill_start_key_binding\n"
	"FormatText ChecksumName = title_icon \"%i_pro\" i = ( THEME_PREFIXES [ current_theme_prefix ] )\n"
	"build_theme_sub_title title = \"RUN STATS\" title_icon = <title_icon>\n"
	"FormatText ChecksumName = paused_icon \"%i_paused_icon\" i = ( THEME_PREFIXES [ current_theme_prefix ] )\n"
	"build_theme_box_icons icon_texture = <paused_icon>\n"
	"build_grunge_piece\n"
	"build_top_bar pos = (0,62)\n"
	"CreateScreenElement { type = ContainerElement parent = progress_anchor id = progress_menu dims = (640,480) pos = (320,640) }\n"
	"AssignAlias id = progress_menu alias = current_menu_anchor\n"
	"theme_background width = 6.35 pos = (320,85) num_parts = 10.5\n"
	"FormatText ChecksumName = text_rgba \"%i_HIGHLIGHTED_TEXT_COLOR\" i = ( THEME_COLOR_PREFIXES [ current_theme_prefix ] )\n"
	"CreateScreenElement { type = SpriteElement parent = current_menu_anchor id = view_progress_menu_up_arrow texture = up_arrow rgba = [ 128 128 128 85 ] pos = (300,90) just = [ left top ] z_priority = 3 }\n"
	"CreateScreenElement { type = SpriteElement parent = current_menu_anchor texture = black scale = (2,75) pos = (380,90) just = [ left top ] rgba = [ 0 0 0 128 ] }\n"
	"GetStackedScreenElementPos Y id = view_progress_menu_up_arrow offset = (0,260)\n"
	"CreateScreenElement { type = SpriteElement parent = current_menu_anchor id = view_progress_menu_down_arrow texture = down_arrow rgba = [ 128 128 128 85 ] pos = <pos> just = [ left top ] z_priority = 3 }\n"
	"CreateScreenElement { type = VScrollingMenu parent = current_menu_anchor id = vs1 dims = (640,245) pos = (54,110) just = [ left top ] internal_just = [ center top ] }\n"
	"CreateScreenElement { type = VMenu parent = <id> id = progress_vmenu pos = (0,0) just = [ left top ] internal_just = [ left top ] dont_allow_wrap "
	"event_handlers = [ { pad_up menu_vert_blink_arrow params = { id = view_progress_menu_up_arrow rgba = <text_rgba> } } "
	"{ pad_down menu_vert_blink_arrow params = { id = view_progress_menu_down_arrow rgba = <text_rgba> } } "
	"{ pad_up generic_menu_up_or_down_sound params = { up } } { pad_down generic_menu_up_or_down_sound params = { down } } ] }\n"
	"AssignAlias id = progress_vmenu alias = current_menu\n"
	"SetScreenElementProps { id = current_menu event_handlers = [ { pad_back generic_menu_pad_back params = { callback = desktop_demented_stats_exit } } ] }\n"
	"DesktopDementedStatRows\n"
	"DoScreenElementMorph id = current_menu_anchor pos = (320,240) time = 0.2\n"
	"DoScreenElementMorph id = progress_vmenu time = 0.2 pos = (0,-200)\n"
	"FireEvent type = focus target = current_menu\n"
	"endscript\n"
	"script desktop_demented_stat_row\n"
	"if GotParam sep\n"
	"progress_menu_add_item id1 = progress_vmenu seperator\n"
	"else\n"
	"progress_menu_add_item id1 = progress_vmenu left_col_text = <text> right_col_text = <value>\n"
	"endif\n"
	"endscript\n"
	"script desktop_demented_stats_exit\n"
	"if ObjectExists id = progress_anchor\n"
	"DestroyScreenElement id = progress_anchor\n"
	"wait 1 gameframe\n"
	"endif\n"
	"if ObjectExists id = box_icon\n"
	"DestroyScreenElement id = box_icon\n"
	"wait 1 gameframe\n"
	"endif\n"
	"if ObjectExists id = box_icon_2\n"
	"DestroyScreenElement id = box_icon_2\n"
	"wait 1 gameframe\n"
	"endif\n"
	"if ObjectExists id = grunge_anchor\n"
	"DestroyScreenElement id = grunge_anchor\n"
	"wait 1 gameframe\n"
	"endif\n"
	"create_pause_menu\n"
	"endscript\n"
	// Chaos Fragile / Perma Bail: the out-of-bounds banner's look, kept up
	"script desktop_chaos_banner\n"
	"if ObjectExists id = <id>\n"
	"DestroyScreenElement id = <id>\n"
	"endif\n"
	"Create_Panel_Message style = desktop_chaos_banner_style id = <id> text = <text> pos = <pos> rgba = [ 128 16 16 128 ]\n"
	"endscript\n"
	"script desktop_chaos_banner_style\n"
	"Domorph alpha = 0 scale = 0\n"
	"Domorph alpha = 1 time = 0.25 scale = 1.3\n"
	"Domorph time = 0.15 scale = 1\n"
	"endscript\n"
	"script desktop_chaos_banner_off\n"
	"if ObjectExists id = <id>\n"
	"DestroyScreenElement id = <id>\n"
	"endif\n"
	"endscript\n"
	"script desktop_demented_teleport\n"
	"ResetSkaters node_number = <node_number>\n"
	"endscript\n"
	"script desktop_demented_nosave\n"
	"wait 2 frames\n"
	"FireEvent type = goal_wait_for_save\n"
	"endscript\n"
	// run over (Perma Bail, out of lives): the summary, then the main menu
	"script desktop_demented_end\n"
	"wait 90 frames\n"
	"if ObjectExists id = current_menu_anchor\n"
	"DestroyScreenElement id = current_menu_anchor\n"
	"endif\n"
	"PauseGame\n"
	"FormatText TextName = text2 \"\\c1%r\\n\\n%t\" r = <reason> t = <text>\n"
	"create_dialog_box { title = <title> title_font = testtitle text = <text2> pos = (320,240) just = [ center center ] "
	"text_rgba = [ 88 105 112 128 ] text_dims = (330,0) line_spacing = 0.85 "
	"buttons = [ { font = small text = \"OK\" pad_choose_script = desktop_demented_quit } ] delay_input }\n"
	"endscript\n"
	"script desktop_demented_quit\n"
	"dialog_box_exit\n"
	"DesktopDementedEndRun\n"
	"level_select_change_level_quit level = load_skateshop\n"
	"endscript\n"
	// A small one-line notice top right, under the score, gone after 3 s
	// (Demented lives and time; lost with the achievements in 1a0b8b1, put
	// back). sound = optional.
	"script desktop_toast rgba = [ 128 128 128 110 ]\n"
	"KillSpawnedScript name = desktop_toast_fade\n"
	"if ScreenElementExists id = desktop_toast_el\n"
	"DestroyScreenElement id = desktop_toast_el\n"
	"endif\n"
	"SetScreenElementLock id = root_window off\n"
	"CreateScreenElement { type = TextElement parent = root_window id = desktop_toast_el font = small text = <text> pos = (628,64) just = [ right top ] scale = 0.75 rgba = <rgba> z_priority = 50 }\n"
	"if GotParam sound\n"
	"PlaySound <sound> vol = 130\n"
	"endif\n"
	"SpawnScript desktop_toast_fade\n"
	"endscript\n"
	"script desktop_toast_fade\n"
	"wait 180 frames\n"
	"if ScreenElementExists id = desktop_toast_el\n"
	"DoScreenElementMorph id = desktop_toast_el alpha = 0 time = 0.4\n"
	"endif\n"
	"wait 25 frames\n"
	"if ScreenElementExists id = desktop_toast_el\n"
	"DestroyScreenElement id = desktop_toast_el\n"
	"endif\n"
	"endscript\n"
	// Pro Skater 4 career notices (level unlocked, saved, Pro Challenges,
	// turned pro); lost with the achievements in 1a0b8b1, put back
	"script desktop_th4_autoload\n"
	"LoadFromMemoryCard Name = <filename> type = PS4Career\n"
	"endscript\n"
	// PRO SKATER 4 > Load Career: the files menu, then the skater select
	"script desktop_th4_load\n"
	"dialog_box_exit\n"
	"destroy_main_menu\n"
	"Skater : Hide\n"
	"Change RetryScript = desktop_th4_load_retry\n"
	"Change AbortScript = desktop_th4_load_back\n"
	"Change DoneScript = desktop_th4_load_done\n"
	"Change SavingOrLoading = Loading\n"
	"check_card FileType = PS4Career\n"
	"launch_files_menu FileType = PS4Career\n"
	"endscript\n"
	"script desktop_th4_load_retry\n"
	"memcard_menus_cleanup\n"
	"desktop_th4_load\n"
	"endscript\n"
	"script desktop_th4_load_back\n"
	"memcard_menus_cleanup\n"
	"ResetAbortAndDoneScripts\n"
	"Skater : Unhide\n"
	"create_career_options_menu desktop_game = 4\n"
	"endscript\n"
	"script desktop_th4_load_done\n"
	"memcard_menus_cleanup\n"
	"ResetAbortAndDoneScripts\n"
	"Skater : Unhide\n"
	"desktop_th4_pick\n"
	"endscript\n"
	// Start New / Load Career over careers in memory: THUG's own warning
	"script desktop_th4_warning\n"
	"FireEvent type = unfocus target = current_menu_anchor\n"
	"DoScreenElementMorph id = career_options_vmenu alpha = 0 time = 0.1\n"
	"create_snazzy_dialog_box { title = <title> text = \"Warning !\\nAny unsaved changes to your PS4 CAREER will be lost.\\nContinue ?\" text_dims = (400,0) no_bg pad_back_script = cancel_new_career "
	"buttons = [ { font = small text = \"No\" pad_choose_script = cancel_new_career } { font = small text = \"Yes\" pad_choose_script = career_options_menu_exit pad_choose_params = { new_menu_script = <next> <how> } } ] }\n"
	"endscript\n"
	"script desktop_th4_new_all\n"
	"DesktopTH4Career reset\n"
	"desktop_th4_pick\n"
	"endscript\n"
	"script desktop_th4_toast\n"
	"create_panel_message id = desktop_th4_toast text = <text> pos = (320,140) rgba = [ 40 110 128 128 ] time = 5000\n"
	"PlaySound GotStat04 vol = 150\n"
	"endscript\n"
	// Pro Skater 3 career (desktop_th3_glue.cpp): notices, SKATE letters
	// and the secret tape (spinning, hovering, like THPS3's), THPS3's own
	// goal scripts' Got_ calls, the goals left at a run's start
	"script desktop_th3_msg frames = 150\n"
	"desktop_th3_block id = desktop_th3_msg text = <text> pos = (320,150) rgba = [ 128 120 60 128 ] dims = (560,0) scale = 1 frames = <frames>\n"
	"PlaySound GotStat04 vol = 150\n"
	"endscript\n"
	"script desktop_th3_goals frames = 240\n"
	"desktop_th3_block id = desktop_th3_msg text = <text> pos = (320,150) rgba = [ 128 128 128 110 ] dims = (520,0) scale = 0.75 frames = <frames>\n"
	"endscript\n"
	// several lines (a TextElement takes one line of up to 95 characters)
	"script desktop_th3_block\n"
	"if ScreenElementExists id = <id>\n"
	"DestroyScreenElement id = <id>\n"
	"endif\n"
	"SetScreenElementLock id = root_window off\n"
	"CreateScreenElement { type = TextBlockElement parent = root_window id = <id> font = small text = <text> dims = <dims> allow_expansion pos = <pos> just = [ center top ] internal_just = [ center top ] scale = <scale> rgba = <rgba> z_priority = 40 not_focusable }\n"
	"RunScriptOnScreenElement id = <id> desktop_th3_block_die params = { frames = <frames> }\n"
	"endscript\n"
	// THPS3's level intro (desktop_th3_glue.cpp): the level's camera with its
	// name and goals, X skips it; the competitions play THPS3's rules
	// (comp_scripts.qb CompIntroSequence2, its texts and cameras)
	"script desktop_th3_intro frames = 600\n"
	"Skater : DisablePlayerInput\n"
	"PlaySkaterCamAnim skater = 0 name = <cam>\n"
	"wait 10 gameframes\n"
	"SetSkaterCamAnimSkippable skater = 0 Skippable = 1\n"
	"desktop_th3_block id = desktop_th3_intro_t text = <title> pos = (320,70) rgba = [ 128 120 60 128 ] dims = (560,0) scale = 1.6 frames = 100000\n"
	"desktop_th3_block id = desktop_th3_intro_g text = <text> pos = (320,140) rgba = [ 128 128 128 110 ] dims = (520,0) scale = 0.75 frames = 100000\n"
	"PlaySound GotStat04 vol = 150\n"
	"desktop_th3_intro_wait cam = <cam> frames = <frames>\n"
	"desktop_th3_intro_end\n"
	"endscript\n"
	"script desktop_th3_intro_rule frames = 240\n"
	"if NOT GotParam same\n"
	"PlaySkaterCamAnim skater = 0 name = <cam>\n"
	"wait 10 gameframes\n"
	"SetSkaterCamAnimSkippable skater = 0 Skippable = 1\n"
	"endif\n"
	"PlaySound goaldone\n"
	"desktop_th3_block id = desktop_th3_intro_g text = <text> pos = (320,140) rgba = [ 128 128 128 110 ] dims = (520,0) scale = 1 frames = 100000\n"
	"desktop_th3_intro_wait cam = <cam> frames = <frames>\n"
	"endscript\n"
	// a camera ends, X is pressed, or its time is up (a camera that loops
	// or doesn't exist in the level must never hold the run back)
	"script desktop_th3_intro_wait\n"
	"<n> = 0\n"
	"begin\n"
	"if SkaterCamAnimFinished skater = 0 name = <cam>\n"
	"break\n"
	"endif\n"
	"if ( <n> > 20 )\n"
	"if ControllerPressed X\n"
	"desktop_th3_intro_end\n"
	"break\n"
	"endif\n"
	"endif\n"
	"if ( <n> > <frames> )\n"
	"break\n"
	"endif\n"
	"<n> = ( <n> + 1 )\n"
	"wait 1 gameframe\n"
	"repeat\n"
	"endscript\n"
	"script desktop_th3_intro_comp\n"
	"Skater : DisablePlayerInput\n"
	"DesktopTH3Comp params\n"
	"desktop_th3_block id = desktop_th3_intro_t text = \"Competition Rules\" pos = (320,70) rgba = [ 128 120 60 128 ] dims = (560,0) scale = 1.6 frames = 100000\n"
	"if DesktopTH3Run intro_on\n"
	"DesktopTH3Comp run = <Comp_CamRulesRuns_Script>\n"
	"desktop_th3_intro_rule cam = <CameraCompRules_Runs> text = \"Each Run Is 1 Minute\" frames = 170\n"
	"endif\n"
	"if DesktopTH3Run intro_on\n"
	"desktop_th3_intro_rule cam = <CameraCompRules_Runs> text = \"Skaters Get 3 Runs\" same\n"
	"endif\n"
	"if DesktopTH3Run intro_on\n"
	"DesktopTH3Comp run = <Comp_CamRulesBails_Script>\n"
	"desktop_th3_intro_rule cam = <CameraCompRules_Bails> text = \"Bails Hurt Scores\"\n"
	"endif\n"
	"if DesktopTH3Run intro_on\n"
	"DesktopTH3Comp run = <Comp_CamRulesScores_Script>\n"
	"desktop_th3_intro_rule cam = <CameraCompRules_Scores> text = \"Average Of Top 2 Runs Is\\nYour Final Score\"\n"
	"endif\n"
	"if DesktopTH3Run intro_on\n"
	"DesktopTH3Comp run = <Comp_CamRulesMedals_Script>\n"
	"desktop_th3_intro_rule cam = <CameraCompRules_Medals> text = \"Finish Top 3 For A Medal\"\n"
	"endif\n"
	"if DesktopTH3Run intro_on\n"
	"DesktopTH3Comp run = <Comp_CamRulesList_Script>\n"
	"desktop_th3_intro_rule cam = <CameraCompRules_List> text = \"Each Run Is 1 Minute\\nSkaters Get 3 Runs\\nBails Hurt Scores\\nAverage Of Top 2 Runs Is Your Final Score\\nFinish Top 3 For A Medal\"\n"
	"endif\n"
	"desktop_th3_intro_end\n"
	"endscript\n"
	"script desktop_th3_comp_line\n"
	"SetScreenElementLock id = root_window off\n"
	"if ScreenElementExists id = <id>\n"
	"DestroyScreenElement id = <id>\n"
	"endif\n"
	"if ChecksumEquals a = <just_x> b = left\n"
	"CreateScreenElement { type = TextElement parent = root_window id = <id> font = small text = <text> pos = <pos> just = [ left center ] scale = <scale> rgba = <rgba> z_priority = 40 not_focusable }\n"
	"else\n"
	"if ChecksumEquals a = <just_x> b = right\n"
	"CreateScreenElement { type = TextElement parent = root_window id = <id> font = small text = <text> pos = <pos> just = [ right center ] scale = <scale> rgba = <rgba> z_priority = 40 not_focusable }\n"
	"else\n"
	"CreateScreenElement { type = TextElement parent = root_window id = <id> font = small text = <text> pos = <pos> just = [ center center ] scale = <scale> rgba = <rgba> z_priority = 40 not_focusable }\n"
	"endif\n"
	"endif\n"
	"endscript\n"
	"script desktop_th3_comp_kill\n"
	"if ScreenElementExists id = <id>\n"
	"DestroyScreenElement id = <id>\n"
	"endif\n"
	"endscript\n"
	"script desktop_th3_comp_msg\n"
	"desktop_th3_block id = <id> text = <text> pos = <pos> rgba = [ 128 120 60 128 ] dims = (560,0) scale = <scale> frames = 100000\n"
	"endscript\n"
	"script desktop_th3_comp_msg_off\n"
	"if ScreenElementExists id = <id>\n"
	"DestroyScreenElement id = <id>\n"
	"endif\n"
	"endscript\n"
	"script desktop_th3_comp_msgs_off\n"
	"desktop_th3_comp_msg_off id = desktop_th3_comp_t\n"
	"desktop_th3_comp_msg_off id = desktop_th3_comp_c\n"
	"desktop_th3_comp_msg_off id = desktop_th3_comp_x\n"
	"endscript\n"
	"script desktop_th3_comp_press\n"
	"desktop_th3_block id = desktop_th3_comp_x text = \"Press \\m0 to Continue\" pos = (320,400) rgba = [ 128 128 128 110 ] dims = (560,0) scale = 0.8 frames = 100000\n"
	"wait 20 gameframes\n"
	"<n> = 0\n"
	"begin\n"
	"if ControllerPressed X\n"
	"break\n"
	"endif\n"
	"if DesktopTH3Comp auto\n"
	"break\n"
	"endif\n"
	"<n> = ( <n> + 1 )\n"
	"wait 1 gameframe\n"
	"repeat\n"
	"desktop_th3_comp_msg_off id = desktop_th3_comp_x\n"
	"endscript\n"
	"script desktop_th3_comp_cam frames = 600\n"
	"wait 10 gameframes\n"
	"SetSkaterCamAnimSkippable skater = 0 Skippable = 1\n"
	"<n> = 0\n"
	"begin\n"
	"if SkaterCamAnimFinished skater = 0 name = <cam>\n"
	"break\n"
	"endif\n"
	"if ( <n> > <frames> )\n"
	"break\n"
	"endif\n"
	"<n> = ( <n> + 1 )\n"
	"wait 1 gameframe\n"
	"repeat\n"
	"endscript\n"
	"script desktop_th3_comp_wait\n"
	"kill_start_key_binding\n"
	"DesktopTH3Comp params\n"
	"KillSkaterCamAnim all\n"
	"DesktopTH3Comp skater = <CompWaypointStart>\n"
	"Skater : DisablePlayerInput\n"
	"desktop_th3_comp_msg id = desktop_th3_comp_t text = <text> pos = (320,150) scale = 1.6\n"
	"desktop_th3_comp_press\n"
	"desktop_th3_comp_msg_off id = desktop_th3_comp_t\n"
	"Skater : EnablePlayerInput\n"
	"PauseMusic 0\n"
	"restore_start_key_binding\n"
	"DesktopTH3Comp go\n"
	"endscript\n"
	"script desktop_th3_comp_judged\n"
	"kill_start_key_binding\n"
	"DesktopTH3Comp params\n"
	"Skater : DisablePlayerInput\n"
	"PauseMusic 1\n"
	"if NOT GotParam leaders_only\n"
	"DesktopTH3Comp run = <Comp_CamJudged_Script>\n"
	"KillSkaterCamAnim all\n"
	"PlaySkaterCamAnim skater = 0 name = <CameraJudgeFlyBy> play_hold\n"
	"DesktopTH3Comp skater = Waypoint_Skater_Judged\n"
	"Skater : DisablePlayerInput\n"
	"DesktopTH3Comp run = <Comp_CamJudgedHold_Script>\n"
	"wait 30 gameframes\n"
	"DesktopTH3Comp screen = judges title = <title>\n"
	"desktop_th3_comp_press\n"
	"DesktopTH3Comp screen = off\n"
	"endif\n"
	"DesktopTH3Comp run = <Comp_CamJudgedChange_Script>\n"
	"KillSkaterCamAnim all\n"
	"PlaySkaterCamAnim skater = 0 name = <CameraSkaterJudged> play_hold\n"
	"wait 10 gameframes\n"
	"DesktopTH3Comp screen = leaders\n"
	"desktop_th3_comp_press\n"
	"DesktopTH3Comp screen = off\n"
	"DesktopTH3Comp run = <Comp_CamJudgedEnd_Script>\n"
	"DesktopTH3Comp judged_done\n"
	"endscript\n"
	"script desktop_th3_comp_place\n"
	"kill_start_key_binding\n"
	"DesktopTH3Comp params\n"
	"Skater : DisablePlayerInput\n"
	"Kill prefix = <CompNormalPeds>\n"
	"Create prefix = <CompEndPeds>\n"
	"if GotParam lose\n"
	"DesktopTH3Comp skater = Waypoint_Skater_Judged\n"
	"else\n"
	"if NOT DesktopTH3Comp skater = <podium>\n"
	"DesktopTH3Comp skater = Waypoint_Skater_1st\n"
	"endif\n"
	"endif\n"
	"Skater : DisablePlayerInput\n"
	"DesktopTH3Comp run = <Comp_CamEndCrowd_Script>\n"
	"KillSkaterCamAnim all\n"
	"PlaySkaterCamAnim skater = 0 name = <CameraCompEnd_Crowd>\n"
	"wait 30 gameframes\n"
	"desktop_th3_comp_msg id = desktop_th3_comp_t text = \"Final Results\" pos = (320,90) scale = 1.4\n"
	"desktop_th3_comp_cam cam = <CameraCompEnd_Crowd>\n"
	"desktop_th3_comp_msg_off id = desktop_th3_comp_t\n"
	"if GotParam lose\n"
	"PlaySkaterCamAnim skater = 0 name = <CameraSkaterJudged> play_hold\n"
	"wait 1 second\n"
	"desktop_th3_comp_msg id = desktop_th3_comp_c text = <lose_text> pos = (320,300) scale = 1.2\n"
	"else\n"
	"PlaySkaterCamAnim skater = 0 name = <CameraCompEnd_Win>\n"
	"wait 30 gameframes\n"
	"desktop_th3_comp_msg id = desktop_th3_comp_t text = <place_text> pos = (320,90) scale = 1.6\n"
	"desktop_th3_comp_cam cam = <CameraCompEnd_Win>\n"
	"desktop_th3_comp_msg_off id = desktop_th3_comp_t\n"
	"DesktopTH3Comp run = <Comp_CamEndFinal_Script>\n"
	"PlaySkaterCamAnim skater = 0 name = <CameraCompEnd_Final>\n"
	"wait 30 gameframes\n"
	"desktop_th3_comp_msg id = desktop_th3_comp_c text = <congrats> pos = (320,300) scale = 1.2\n"
	"desktop_th3_comp_cam cam = <CameraCompEnd_Final>\n"
	"PlaySkaterCamAnim skater = 0 name = <CameraCompEnd_Hold> play_hold\n"
	"endif\n"
	"desktop_th3_comp_press\n"
	"desktop_th3_comp_msg_off id = desktop_th3_comp_c\n"
	"DesktopTH3Comp place_done\n"
	"PauseGame\n"
	"create_pause_menu no_exit\n"
	"endscript\n"
	"script desktop_th3_intro_end\n"
	"if NOT DesktopTH3Run intro_on\n"
	"return\n"
	"endif\n"
	"PlaySkaterCamAnim skater = 0 stop\n"
	"if ScreenElementExists id = desktop_th3_intro_t\n"
	"DestroyScreenElement id = desktop_th3_intro_t\n"
	"endif\n"
	"if ScreenElementExists id = desktop_th3_intro_g\n"
	"DestroyScreenElement id = desktop_th3_intro_g\n"
	"endif\n"
	"Skater : EnablePlayerInput\n"
	"DesktopTH3Run intro_done\n"
	"endscript\n"
	"script desktop_th3_block_die\n"
	"wait <frames> frames\n"
	"DoMorph alpha = 0 time = 0.3\n"
	"Die\n"
	"endscript\n"
	// cfuncs.cpp: an object's script Created its own node, then Died
	// (THPS3 Foundry bucket operator): create it again once it is gone
	"script desktop_create_later\n"
	"wait 2 frames\n"
	"Create Name = <Name>\n"
	"endscript\n"
	// THPS3's Obj_CycleAnim (its ped scripts, th3_import.py): play the
	// animation NumCycles times and wait for it
	"script Obj_CycleAnim\n"
	"Obj_PlayAnim Anim = <Anim>\n"
	"Obj_WaitAnimFinished\n"
	"if GotParam NumCycles\n"
	"begin\n"
	"if ( <NumCycles> = 1 )\n"
	"break\n"
	"endif\n"
	"Obj_PlayAnim Anim = <Anim> BlendPeriod = 0\n"
	"Obj_WaitAnimFinished\n"
	"NumCycles = ( <NumCycles> - 1 )\n"
	"repeat\n"
	"endif\n"
	"endscript\n"
	// THPS3 ped dodge (desktop_th3_peds.cpp): dive out of the skater's way,
	// then LandedEscapeJump, which THPS3's Ped_AvoidSkaterScript waits for
	"script Ped_AvoidSkater\n"
	"Obj_StopAlongPath\n"
	"if DesktopTH3AvoidDir <...>\n"
	"Obj_PlayAnim Anim = <desktop_anim> BlendPeriod = 0.1\n"
	"Obj_Jump heading = <desktop_dir> speed = 150 gravity = -360 land_height = <desktop_y>\n"
	"Obj_SpawnScript desktop_th3_dodge_land\n"
	"else\n"
	"Obj_SpawnScript desktop_th3_dodge_land\n"
	"endif\n"
	"endscript\n"
	"script desktop_th3_dodge_land\n"
	"Obj_WaitJumpFinished\n"
	"Obj_WaitAnimFinished\n"
	"LaunchEvent type = LandedEscapeJump\n"
	"endscript\n"
	// THAW functions ReTHAWed's THPS3 level scripts call that THUG lacks:
	// Foundry's molten tubs and pours (sk3_killskater_lava: the skater was
	// never killed, fell through and got stuck), THAW's immediate spawns
	"script sk3_killskater_lava\n"
	"sk3_killskater <...>\n"
	"endscript\n"
	"script Obj_SpawnScriptNow\n"
	"Obj_SpawnScript <...>\n"
	"endscript\n"
	"script Obj_SpawnScriptLater\n"
	"Obj_SpawnScript <...>\n"
	"endscript\n"
	"script Obj_StopMovingAndRotating\n"
	"Obj_StopMoving\n"
	"Obj_StopRotating\n"
	"endscript\n"
	// THPS3's skater side of a ped knocking the skater down / being shoved
	"script PedKnockDown\n"
	"goto SkaterCollideBail\n"
	"endscript\n"
	"script SkaterPushPed\n"
	"endscript\n"
	"script desktop_th3_pickup\n"
	"PlaySound GapSound vol = 100\n"
	"endscript\n"
	"script desktop_th3_obj\n"
	"if ObjectExists id = <name>\n"
	"<name> : Die\n"
	"endif\n"
	"CreateCompositeObject { Components = [ { component = motion } { component = model model = <model> } ] Params = { name = <name> } }\n"
	"<name> : Obj_SetPosition Position = <pos>\n"
	"<name> : Obj_Hover Amp = 6 Freq = 2\n"
	"<name> : Obj_RotY speed = 200\n"
	"endscript\n"
	// Pro Skater 1's goal objects (Warehouse boxes...): they stand still, no
	// hover or spin like the letters (PS1: static level objects)
	"script desktop_th1_obj\n"
	"if ObjectExists id = <name>\n"
	"<name> : Die\n"
	"endif\n"
	"CreateCompositeObject { Components = [ { component = motion } { component = model model = <model> } ] Params = { name = <name> } }\n"
	"<name> : Obj_SetPosition Position = <pos>\n"
	"endscript\n"
	"script desktop_th3_obj_kill\n"
	"if ObjectExists id = <name>\n"
	"<name> : Die\n"
	"endif\n"
	"endscript\n"
	// The career's pause menu, THPS3's own list (game.qb RefreshGameMenu,
	// career, in its order): create_pause_menu runs this instead of THUG's
	// Single Session items (no High Score Run items, no Change Level, Quit...).
	// Once a run is over (time up or End Run) the menu is THPS3's end-of-run
	// one (Refresh_EndofRunMenu, the items THUG has a match for), with no
	// way back to the level but a new run: no skating with no clock.
	"script desktop_th3_pause_items\n"
	"if DesktopTH3Run over\n"
	"desktop_th3_end_items <...>\n"
	"return\n"
	"endif\n"
	"make_sprite_menu_item text = \"Continue\" id = menu_continue pad_choose_script = handle_pause_continue pad_choose_sound = generic_pause_exit_sound\n"
	"make_text_sprite texture = <continue_icon> parent = menu_continue\n"
	"make_sprite_menu_item text = \"Retry\" id = menu_desktop_th3_retry pad_choose_script = menu_select pad_choose_params = { stop_streams menu_select_script = desktop_th3_retry }\n"
	"make_text_sprite texture = <retry_icon> parent = menu_desktop_th3_retry\n"
	"make_sprite_menu_item text = \"Edit Tricks\" id = menu_desktop_th3_tricks pad_choose_script = create_edit_tricks_menu\n"
	"make_text_sprite texture = <edit_skater_icon> parent = menu_desktop_th3_tricks\n"
	"make_sprite_menu_item text = \"View Goals List\" id = menu_desktop_th3_goals pad_choose_script = desktop_th3_goals_list\n"
	"make_text_sprite texture = <view_icon> parent = menu_desktop_th3_goals\n"
	"make_sprite_menu_item text = \"Sound Options\" id = menu_desktop_th3_sound pad_choose_script = launch_sound_options_menu pad_choose_params = { from_options }\n"
	"make_text_sprite texture = <options_icon> parent = menu_desktop_th3_sound\n"
	"if DesktopTH3Run comp\n"
	"<end_text> = \"End Competition\"\n"
	"else\n"
	"<end_text> = \"End Run\"\n"
	"endif\n"
	"make_sprite_menu_item text = <end_text> id = menu_desktop_th3_end pad_choose_script = desktop_th3_end_run\n"
	"make_text_sprite texture = <end_icon> parent = menu_desktop_th3_end\n"
	"make_sprite_menu_item text = \"Skip to Restart\" id = menu_desktop_th3_restart pad_choose_script = launch_restart_menu\n"
	"make_text_sprite texture = <model_icon> parent = menu_desktop_th3_restart\n"
	"endscript\n"
	"script desktop_th3_end_items\n"
	"make_sprite_menu_item text = \"Continue\" id = menu_desktop_th3_next pad_choose_script = desktop_th3_new_run\n"
	"make_text_sprite texture = <continue_icon> parent = menu_desktop_th3_next\n"
	"if DesktopTH3Run comp\n"
	"<retry_text> = \"Restart Comp\"\n"
	"else\n"
	"<retry_text> = \"Retry\"\n"
	"endif\n"
	"make_sprite_menu_item text = <retry_text> id = menu_desktop_th3_retry pad_choose_script = desktop_th3_new_run\n"
	"make_text_sprite texture = <retry_icon> parent = menu_desktop_th3_retry\n"
	"make_sprite_menu_item text = \"Change Level\" id = menu_desktop_th3_level pad_choose_script = launch_level_select_menu\n"
	"make_text_sprite texture = <level_icon> parent = menu_desktop_th3_level\n"
	"make_sprite_menu_item text = \"Edit Tricks\" id = menu_desktop_th3_tricks pad_choose_script = create_edit_tricks_menu\n"
	"make_text_sprite texture = <edit_skater_icon> parent = menu_desktop_th3_tricks\n"
	"make_sprite_menu_item text = \"Quit\" id = menu_desktop_th3_quit pad_choose_script = generic_menu_pad_choose pad_choose_params = { callback = launch_quit_game_dialog }\n"
	"make_text_sprite texture = <quit_icon> parent = menu_desktop_th3_quit\n"
	"endscript\n"
	// Retry (pause menu, after menu_select has closed it) and the end-of-run
	// Continue / Retry: a fresh 2:00 run (1:00 in a competition) from the start
	"script desktop_th3_retry\n"
	"DesktopTH3Run retry\n"
	"endscript\n"
	"script desktop_th3_new_run\n"
	"exit_pause_menu\n"
	"DesktopTH3Run retry\n"
	"endscript\n"
	// End Run / End Competition (THPS3's EndRun): the clock stops, the run
	// ends when the skater lands, then the high scores and the end-of-run menu
	"script desktop_th3_end_run\n"
	"if DesktopTH3Run end\n"
	"exit_pause_menu\n"
	"else\n"
	"create_pause_menu no_exit\n"
	"endif\n"
	"endscript\n"
	"script desktop_th3_goals_list\n"
	"DesktopTH3Run goals\n"
	"if ObjectExists id = current_menu_anchor\n"
	"DestroyScreenElement id = current_menu_anchor\n"
	"endif\n"
	"if ObjectExists id = menu_parts_anchor\n"
	"DestroyScreenElement id = menu_parts_anchor\n"
	"endif\n"
	"create_dialog_box { title = <title> text = <text> pos = (320,240) just = [ center center ] text_rgba = [ 88 105 112 128 ] text_dims = (460,0) text_scale = 0.8 "
	"pad_back_script = desktop_th3_goals_back buttons = [ { font = small text = \"Back\" pad_choose_script = desktop_th3_goals_back } ] }\n"
	"endscript\n"
	"script desktop_th3_goals_back\n"
	"dialog_box_exit\n"
	"create_pause_menu\n"
	"endscript\n"
	"script Got_TrickSpot\n"
	"DesktopTH3Got goal = 5\n"
	"endscript\n"
	"script Got_Scripted1\n"
	"DesktopTH3Got goal = 6\n"
	"endscript\n"
	"script Got_Scripted2\n"
	"DesktopTH3Got goal = 7\n"
	"endscript\n"
	"script Got_Scripted3\n"
	"DesktopTH3Got goal = 8\n"
	"endscript\n"
	// THPS3's goal cameras stop the run's clock (desktop_th3_glue.cpp)
	"script PauseClock\n"
	"DesktopTH3Run clock_pause\n"
	"endscript\n"
	"script UnPauseClock\n"
	"DesktopTH3Run clock_resume\n"
	"endscript\n"
	// College's first-visit intro (SCH_Ped_ExplainsGoals): the skater is
	// frozen until the photo guy has walked up and talks. If he never gets
	// there (his walk path or anims), hand the skater back after 25 s.
	// THUG's FreezeSkater plays StandIdle, which THUG's skater doesn't have
	"script desktop_th4_freeze\n"
	"SwitchOnBoard\n"
	"ClearExceptions\n"
	"SetQueueTricks NoTricks\n"
	"DisablePlayerInput\n"
	"SetRollingFriction 10000\n"
	"PlayAnim Anim = Idle Cycle\n"
	"endscript\n"
	"script desktop_th4_intro_guard\n"
	"wait 25 seconds\n"
	"printf \"PS4 career: College intro stuck, skater handed back\"\n"
	"SetButtonEventMappings unblock_menu_input\n"
	"SCH_Ped_ExplainsGoalsDone\n"
	"endscript\n"
	// Pro Skater 4 career after the skater select: its own skateshop menu
	// (Play Career instead of Play Level, Marcus 2026-11-30)
	"script desktop_th4_ss_menu\n"
	"if ScreenElementExists id = desktop_th4_pp\n"
	"DestroyScreenElement id = desktop_th4_pp\n"
	"endif\n"
	"if ObjectExists id = current_menu_anchor\n"
	"DestroyScreenElement id = current_menu_anchor\n"
	"endif\n"
	"skater : add_skater_to_world\n"
	"skater : BlendperiodOut 0\n"
	"FormatText ChecksumName = title_icon \"%i_career_ops\" i = ( THEME_PREFIXES [ current_theme_prefix ] )\n"
	"make_new_menu { pos = (120,100) internal_just = [ center center ] menu_id = ss_menu vmenu_id = ss_vmenu menu_title = \"\" helper_text = generic_helper_text }\n"
	"build_theme_sub_title title_icon = <title_icon> title = \"PRO SKATER 4\" pos = (-255,73) static\n"
	"build_top_and_bottom_blocks\n"
	"make_mainmenu_3d_plane model = \"mainmenu_bg\\mainmenu_bg.mdl\" scale = (1.25,1.25) pos = (360,217)\n"
	"CreateScreenElement { type = SpriteElement parent = current_menu_anchor id = mm_building texture = ss_sidewall just = [ center center ] pos = (158,218) scale = (1.2,1.25) z_priority = -3 alpha = 1 }\n"
	"make_mainmenu_clouds\n"
	"create_helper_text generic_helper_text\n"
	"kill_start_key_binding\n"
	"SetScreenElementProps { id = ss_vmenu event_handlers = [ { pad_back generic_menu_pad_back params = { callback = ss_menu_exit new_menu_script = launch_select_skater_menu } } ] replace_handlers }\n"
	"make_main_menu_item { text = \"Play Career\" id = ss_play_level pad_choose_script = ss_menu_exit pad_choose_params = { new_menu_script = desktop_th4_career } }\n"
	"if DesktopTH4Career points\n"
	"make_main_menu_item { text = \"Start New Career\" pad_choose_script = desktop_th4_new_warning }\n"
	"endif\n"
	"make_main_menu_item { text = \"Edit Tricks\" pad_choose_script = ss_menu_exit pad_choose_params = { new_menu_script = create_edit_tricks_menu from_ss_menu hide_bg = 1 } }\n"
	"MakeSkaterGoto SkaterSelectAI\n"
	"MakeSkaterGoto SkateshopAI\n"
	"DoScreenElementMorph id = mm_building time = 0.047 scale = (2,1.8) pos = (-40,195)\n"
	"KillSkaterCamAnim all\n"
	"PlaySkaterCamAnim skater = 0 name = skater_select_cam play_hold\n"
	"FireEvent Type = focus target = current_menu_anchor\n"
	"DoScreenElementMorph id = submenu_title_anchor time = 0 pos = (-255,53)\n"
	"DoScreenElementMorph id = submenu_title_anchor time = 0.2 pos = (55,53)\n"
	"DoScreenElementMorph id = current_menu time = 0 pos = (120,412)\n"
	"DoScreenElementMorph id = current_menu time = 0.2 pos = (120,100)\n"
	"endscript\n"
	"script desktop_th4_new_warning\n"
	"FireEvent Type = unfocus target = current_menu_anchor\n"
	"create_snazzy_dialog_box { title = \"New Career\" text = \"Erase this skater's Pro Skater 4 career and start over?\" text_dims = (400,0) no_bg pad_back_script = desktop_th4_new_no "
	"buttons = [ { font = small text = \"No\" pad_choose_script = desktop_th4_new_no } { font = small text = \"Yes\" pad_choose_script = desktop_th4_new_yes } ] }\n"
	"endscript\n"
	"script desktop_th4_new_no\n"
	"dialog_box_exit\n"
	"FireEvent Type = focus target = current_menu_anchor\n"
	"endscript\n"
	"script desktop_th4_new_yes\n"
	"dialog_box_exit\n"
	"DesktopTH4Career new\n"
	"ss_menu_exit new_menu_script = desktop_th4_career\n"
	"endscript\n"
	// level select: a THPS4 level for sale (THPS4's 8 pro points)
	"script desktop_th4_buy_dialog\n"
	"FireEvent Type = unfocus target = current_menu\n"
	"FormatText TextName = prompt \"Spend %c pro points to unlock %l?\" c = <th4_cost> l = <desktop_th4_name>\n"
	"create_dialog_box { title = \" \" text = <prompt> pos = (320,185) just = [ center center ] text_rgba = [ 88 105 112 128 ] text_scale = 1 pad_back_script = desktop_th4_buy_no "
	"buttons = [ { font = small text = \"Yes\" pad_choose_script = desktop_th4_buy_yes pad_choose_params = <...> } { font = small text = \"No\" pad_choose_script = desktop_th4_buy_no } ] }\n"
	"endscript\n"
	"script desktop_th4_buy_no\n"
	"dialog_box_exit\n"
	"FireEvent Type = focus target = current_menu\n"
	"endscript\n"
	"script desktop_th4_buy_yes\n"
	"dialog_box_exit\n"
	"if DesktopTH4Career buy level = <level>\n"
	"RemoveParameter desktop_th4_buy\n"
	"level_select_change_level <...>\n"
	"else\n"
	"FireEvent Type = focus target = current_menu\n"
	"endif\n"
	"endscript\n"
	"script desktop_demented_msg delay = 0\n"
	"if NOT ( <delay> = 0 )\n"
	"wait <delay> frames\n"
	"endif\n"
	"desktop_toast <...>\n"
	"endscript\n"
	// the run clock, bottom right in the goal timer's font, lives above it
	"script desktop_demented_hud_create\n"
	"desktop_demented_hud_off\n"
	"SetScreenElementLock id = root_window off\n"
	"CreateScreenElement { type = ContainerElement parent = root_window id = desktop_demented_hud pos = (0,0) just = [ left top ] }\n"
	"CreateScreenElement { type = TextElement parent = desktop_demented_hud id = desktop_demented_time font = newtimerfont text = \" \" pos = (638,462) just = [ right bottom ] scale = 0.55 rgba = [ 128 128 128 70 ] z_priority = -1 }\n"
	"CreateScreenElement { type = TextElement parent = desktop_demented_hud id = desktop_demented_lives font = small text = \" \" pos = (30,416) just = [ center top ] scale = 0.6 rgba = [ 128 128 128 90 ] z_priority = -1 }\n"
	// Chaos Bounty: the challenge and its clock, top middle
	"CreateScreenElement { type = TextElement parent = desktop_demented_hud id = desktop_prime_texte font = small text = \" \" pos = (320,58) just = [ center center ] scale = 0.9 rgba = [ 128 128 128 120 ] z_priority = -1 }\n"
	"CreateScreenElement { type = TextElement parent = desktop_demented_hud id = desktop_prime_temps font = newtimerfont text = \" \" pos = (320,84) just = [ center center ] scale = 0.5 rgba = [ 128 128 128 110 ] z_priority = -1 }\n"
	"endscript\n"
	"script desktop_prime_pop\n"
	"if ScreenElementExists id = desktop_prime_texte\n"
	"DoScreenElementMorph id = desktop_prime_texte scale = 0\n"
	"DoScreenElementMorph id = desktop_prime_texte scale = 0.9 time = 0.2\n"
	"endif\n"
	"PlaySound GoalMidGood vol = 200\n"
	"endscript\n"
	"script desktop_prime_fail\n"
	"PlaySound GoalFail vol = 200\n"
	"endscript\n"
	// Chaos Ped Rush: the C++ side moves them (desktop_demented.cpp rush_maj)
	"script desktop_ped_rush\n"
	"Obj_ClearException SkaterInAvoidRadius\n"
	"Obj_ClearException SkaterOutOfAvoidRadius\n"
	"Ped_StopMoving\n"
	"GetTags\n"
	"if GotParam walk\n"
	"Obj_PlayAnim Anim = <walk> Cycle speed = 2.6\n"
	"endif\n"
	"begin\n"
	"wait 1 gameframe\n"
	"repeat\n"
	"endscript\n"
	"script desktop_ped_rush_hit\n"
	"GetTags\n"
	"if GotParam attackAnims\n"
	"ped_play_attack_anim\n"
	"endif\n"
	"begin\n"
	"wait 1 gameframe\n"
	"repeat\n"
	"endscript\n"
	// after the beating the ped just stands there: restarting its walk
	// (ped_initialize_movement / Ped_StartMoving away from its path) is where
	// both Ped Rush crashes happened
	"script desktop_ped_rush_end\n"
	"Ped_StopMoving\n"
	"Obj_PlayAnim Anim = Ped_M_Idle1 Cycle\n"
	"begin\n"
	"wait 1 gameframe\n"
	"repeat\n"
	"endscript\n"
	"script desktop_ped_rush_slap\n"
	"PlaySound BailSlap03\n"
	"endscript\n"
	// one life: the goal givers' star (model arrow), same bob and spin, on screen
	"script desktop_demented_star\n"
	"if ScreenElementExists id = <id>\n"
	"DestroyScreenElement id = <id>\n"
	"endif\n"
	"if GotParam pos\n"
	"if ScreenElementExists id = desktop_demented_hud\n"
	"SetScreenElementLock id = desktop_demented_hud off\n"
	"CreateScreenElement { type = Element3D parent = desktop_demented_hud id = <id> model = \"arrow\" desktop_screen_pos desktop_own_mesh pos = <pos> CameraZ = -6 scale = 0.0055 rgba = <rgba> AngleY = <AngleY> AngVelY = 0.08 HoverParams = { Amp = 9.5 Freq = 1.2 } }\n"
	"endif\n"
	"endif\n"
	"endscript\n"
	"script desktop_demented_hud_off\n"
	"if ScreenElementExists id = desktop_demented_hud\n"
	"DestroyScreenElement id = desktop_demented_hud\n"
	"endif\n"
	"endscript\n";

// Pause menu (create_pause_menu, gamemenu.qb): the item before Change Level,
// and the mode's scripts at the end of the file.
// Demented: the edit tricks menus go read only, as they do during a goal:
// their GoalManager_HasActiveGoals checks become DesktopTricksViewOnly
// (true in Demented, else the goal manager's answer).
static void patch_view_tricks( const unsigned char *qb, const std::vector<Jeton> &j, std::vector<Modif> &m )
{
	static const char *scripts[] = { "create_edit_tricks_menu", "create_edit_tricks_sub_menu",
		"edit_tricks_sub_menu_add_key_combo", "special_tricks_menu_add_slot" };
	const uint32_t actif = crc( "GoalManager_HasActiveGoals" ), neuf = crc( "DesktopTricksViewOnly" );
	int nb = 0;
	for( size_t k = 0; k + 1 < j.size(); ++k )
	{
		if( qb[j[k].pos] != T_SCRIPT ) continue;
		bool ok = false;
		for( int i = 0; i < 4; ++i ) ok |= est_nom( qb, j[k + 1], crc( scripts[i] ));
		if( !ok ) continue;
		for( size_t a = k + 2; a < j.size() && qb[j[a].pos] != T_ENDSCRIPT; ++a )
			if( est_nom( qb, j[a], actif ))
			{
				std::vector<unsigned char> b( 4 );
				for( int i = 0; i < 4; ++i ) b[i] = (unsigned char)( neuf >> ( 8 * i ));
				m.push_back( Modif{ j[a].pos + 1, 4, b } );
				++nb;
			}
	}
	if( nb ) VLOG( "MUS", "edit tricks: %d goal checks now view-only checks", nb );
}

// Demented: single lines of a script wrapped in "if NOT DesktopDemented".
// A line qualifies when it starts with 'debut' and (if 'id_' is set) names
// id = id_ somewhere on it.
static int wrap_lignes( const unsigned char *qb, const std::vector<Jeton> &j, std::vector<Modif> &m,
	const char *script, const char *debut, const char *id_ )
{
	const uint32_t n = crc( script ), d = crc( debut ), id = crc( "id" ), cible = id_ ? crc( id_ ) : 0;
	int nb = 0;
	for( size_t k = 0; k + 1 < j.size(); ++k )
	{
		if( qb[j[k].pos] != T_SCRIPT || !est_nom( qb, j[k + 1], n )) continue;
		for( size_t a = k + 2; a < j.size() && qb[j[a].pos] != T_ENDSCRIPT; ++a )
		{
			const unsigned char pre = qb[j[a - 1].pos];
			if( !( pre == T_EOL || pre == T_EOLNUM ) || !est_nom( qb, j[a], d )) continue;
			size_t f = a + 1;
			bool ok = !cible;
			int prof = 0;	// a { ... } spanning lines belongs to this line
			for( ; f < j.size() && qb[j[f].pos] != T_ENDSCRIPT && ( prof > 0 || ( qb[j[f].pos] != T_EOL && qb[j[f].pos] != T_EOLNUM )); ++f )
			{
				if( qb[j[f].pos] == T_STRUCT ) ++prof;
				else if( qb[j[f].pos] == T_FSTRUCT ) --prof;
				if( cible && f + 2 < j.size() && est_nom( qb, j[f], id ) && qb[j[f + 1].pos] == T_EGAL && est_nom( qb, j[f + 2], cible )) ok = true;
			}
			if( !ok || f >= j.size() || qb[j[f].pos] == T_ENDSCRIPT ) continue;
			Ecrit w1; compile_q( w1, "if NOT DesktopDemented\n" );
			m.push_back( Modif{ j[a].pos, 0, w1.o } );
			Ecrit w2; w2.eol(); compile_q( w2, "endif" );
			m.push_back( Modif{ j[f].pos, 0, w2.o } );
			++nb;
			a = f;
		}
		break;
	}
	if( nb ) VLOG( "MUS", "%s: %d %s lines kept out of Demented", script, nb, debut );
	return nb;
}

// Demented: the pause menu doesn't freeze the game (as in online play). In
// handle_start_pressed the offline block from PauseGame down to its endif
// (pause, goal pause, hiding the goal dialogs) is skipped; the skater
// ignores the pad while menu_state is on, as online.
static void patch_pause_live( const unsigned char *qb, const std::vector<Jeton> &j, std::vector<Modif> &m )
{
	const uint32_t n = crc( "handle_start_pressed" ), pause = crc( "PauseGame" );
	for( size_t k = 0; k + 1 < j.size(); ++k )
	{
		if( qb[j[k].pos] != T_SCRIPT || !est_nom( qb, j[k + 1], n )) continue;
		size_t d = k + 2;
		while( d < j.size() && qb[j[d].pos] != T_ENDSCRIPT && !est_nom( qb, j[d], pause )) ++d;
		if( d >= j.size() || qb[j[d].pos] == T_ENDSCRIPT ) { VLOG( "MUS", "start pressed: PauseGame not found" ); return; }
		int prof = 0;
		size_t f = d;
		for( ; f < j.size() && qb[j[f].pos] != T_ENDSCRIPT; ++f )
		{
			if( qb[j[f].pos] == 37 ) ++prof;
			else if( qb[j[f].pos] == 40 ) { if( prof == 0 ) break; --prof; }
		}
		if( f >= j.size() || qb[j[f].pos] != 40 ) { VLOG( "MUS", "start pressed: layout not as expected" ); return; }
		Ecrit w1; compile_q( w1, "if NOT DesktopDemented\n" );
		m.push_back( Modif{ j[d].pos, 0, w1.o } );
		Ecrit w2; compile_q( w2, "endif\n" );
		m.push_back( Modif{ j[f].pos, 0, w2.o } );
		VLOG( "MUS", "start pressed: no freeze in Demented" );
		return;
	}
}
// Live day/night (desktop_daynight.cpp, Marcus 2026-11-28): the clock's look,
// put on by DesktopDayNightUpdate. desktop_tod_now is also what a mission's
// or cutscene's script_change_tod runs instead of its own time of day.
static const char *s_daynight_scripts =
	"script desktop_tod_now\n"
	"DesktopDayNightValues\n"
	"change lev_red = <lev_red>\n"
	"change lev_green = <lev_green>\n"
	"change lev_blue = <lev_blue>\n"
	"change sky_red = <sky_red>\n"
	"change sky_green = <sky_green>\n"
	"change sky_blue = <sky_blue>\n"
	"change fog_red = <fog_red>\n"
	"change fog_green = <fog_green>\n"
	"change fog_blue = <fog_blue>\n"
	"change fog_alpha = <fog_alpha>\n"
	"change fog_dist = <fog_dist>\n"
	"change Fog_on = <fog_on>\n"
	"return desktop_l = <desktop_l> setcolorz = <setcolorz> skycolor = <skycolor> desktop_couleur = <desktop_couleur>\n"
	"endscript\n"
	"script desktop_daynight_tick\n"
	"KillSpawnedScript name = dynamic_tod\n"
	"desktop_tod_now\n"
	"if ( <desktop_couleur> = 1 )\n"
	"if NOT ( show_all_trick_objects )\n"
	"SetSceneColor color = <setcolorz> sky = <skycolor> lightgroup = outdoor\n"
	"SetSceneColor color = <setcolorz> lightgroup = nolevellights\n"
	"SetSceneColor color = 8421505 lightgroup = indoor\n"
	"endif\n"
	"endif\n"
	"if ( Fog_on )\n"
	"EnableFog\n"
	"SetFogColor r = fog_red b = fog_blue g = fog_green a = fog_alpha\n"
	"SetFogDistance distance = fog_dist\n"
	"else\n"
	"DisableFog\n"
	"endif\n"
	"Get_Skaterlight_direction_levelsq\n"
	"set_level_lights <desktop_l> heading_0 = <heading_0> heading_1 = <heading_1> pitch_0 = <pitch_0> pitch_1 = <pitch_1>\n"
	"endscript\n"
	// a new phase: night/evening lights, headlights, sound boxes, its objects
	"script desktop_daynight_full\n"
	"script_change_tod tod_action = desktop_tod_now\n"
	"desktop_daynight_tick\n"
	"endscript\n"
	// Ped reactions (desktop_peds.cpp): stop, turn, play, walk on, the way
	// the game's own AVOIDSTATE_STOP does it. cheer / wince / flinch face the
	// skater; car just flinches where it stands.
	"script desktop_ped_react\n"
	"Ped_SetLogicState avoid\n"
	"Obj_ClearException SkaterInAvoidRadius\n"
	"Obj_ClearException SkaterOutOfAvoidRadius\n"
	"GetTags\n"
	"ped_stop_movement\n"
	"if NOT GotParam car\n"
	"ped_rotate_to_skater_from_idle\n"
	"endif\n"
	"if GotParam cheer\n"
	"if GotParam clap\n"
	"Obj_PlaySound <clap> vol = 80\n"
	"endif\n"
	"if GotParam impressedAnims\n"
	"ped_play_impressed_anim\n"
	"endif\n"
	"else\n"
	"if GotParam disgustAnims\n"
	"ped_play_disgust_anim\n"
	"endif\n"
	"endif\n"
	"ped_initialize_movement\n"
	"if GotParam stand\n"
	"Ped_SetLogicState generic_standing\n"
	"endif\n"
	"goto ped_return_to_precollision_state\n"
	"endscript\n"
	// traffic about to drive into the skater
	"script desktop_car_honk\n"
	"Obj_PlaySound CarHorn_11 vol = 90 pitch = 95\n"
	"wait 0.35 seconds\n"
	"Obj_PlaySound CarHorn_11 vol = 90 pitch = 95\n"
	"endscript\n";


static void patch_pause_extras( const unsigned char *qb, const std::vector<Jeton> &j, std::vector<Modif> &m )
{
	const uint32_t n = crc( "create_pause_menu" ), item = crc( "make_sprite_menu_item" ), niveau = crc( "menu_level_select" ), id = crc( "id" );
	for( size_t k = 0; k + 1 < j.size(); ++k )
	{
		if( qb[j[k].pos] != T_SCRIPT || !est_nom( qb, j[k + 1], n )) continue;
		size_t b = k + 2;
		for( ; b + 2 < j.size() && qb[j[b].pos] != T_ENDSCRIPT; ++b )
			if( est_nom( qb, j[b], id ) && qb[j[b + 1].pos] == T_EGAL && est_nom( qb, j[b + 2], niveau )) break;
		if( b + 2 >= j.size() || qb[j[b].pos] == T_ENDSCRIPT ) { VLOG( "MUS", "pause menu: Change Level not found" ); return; }
		while( b > k && !est_nom( qb, j[b], item )) --b;
		if( b == k ) return;
		// Demented: no Change Level, Edit Skater/Tricks, Retry Last Goal, End
		// Current Goal or View Goals: each item and its SetScreenElementProps
		// get an "if NOT DesktopDemented" around them. Change
		// Level's opening goes in with the Extras item: the two share a position.
		size_t fin_ = b;
		while( fin_ < j.size() && qb[j[fin_].pos] != T_ENDSCRIPT ) ++fin_;
		struct Local { static size_t endif_apres( const unsigned char *qb, const std::vector<Jeton> &j, size_t e, size_t fin )
		{
			int prof = 0;
			for( size_t f = e; f < fin; ++f )
			{
				if( qb[j[f].pos] == 37 ) ++prof;
				else if( qb[j[f].pos] == 40 ) { if( prof == 0 ) return f; --prof; }
			}
			return 0;
		} };
		{
			const size_t f = Local::endif_apres( qb, j, b, fin_ );
			std::string t = s_item_pause;
			if( f ) t += "\nif NOT DesktopDemented\n";
			Ecrit w1; compile_q( w1, t.c_str());
			m.push_back( Modif{ j[b].pos, 0, w1.o } );
			if( f ) { Ecrit w4; compile_q( w4, "endif\n" ); m.push_back( Modif{ j[f].pos, 0, w4.o } ); }
		}
		const uint32_t caches[] = { crc( "menu_cas" ), crc( "menu_retry_goal" ), crc( "menu_end_current_goal" ), crc( "menu_chapters" ), crc( "menu_skip_to_gap" ), crc( "menu_save_game" ) };	// + View Gaps (Marcus)
		const uint32_t props = crc( "SetScreenElementProps" );
		int nb = 0;
		for( size_t e = k + 2; e + 2 < fin_; ++e )
		{
			if( !( est_nom( qb, j[e], id ) && qb[j[e + 1].pos] == T_EGAL )) continue;
			bool ok = false;
			for( int c = 0; c < (int)( sizeof( caches ) / sizeof( caches[0] )); ++c ) ok |= est_nom( qb, j[e + 2], caches[c] );
			if( !ok ) continue;
			size_t d = e;
			while( d > k && !est_nom( qb, j[d], item ) && qb[j[d].pos] != T_EOL && qb[j[d].pos] != T_EOLNUM ) --d;	// this line's item
			if( !est_nom( qb, j[d], item )) continue;	// "id = menu_cas" inside SetScreenElementProps
			// the item's lines end with its SetScreenElementProps { ... }
			size_t g = d;
			while( g < fin_ && !est_nom( qb, j[g], props )) ++g;
			while( g < fin_ && qb[j[g].pos] != T_STRUCT ) ++g;
			int n = 0;
			size_t f = 0;
			for( ; g < fin_; ++g )
			{
				if( qb[j[g].pos] == T_STRUCT ) ++n;
				else if( qb[j[g].pos] == T_FSTRUCT && --n == 0 ) { f = g + 1; break; }
			}
			if( !f || f >= fin_ ) continue;
			Ecrit w3; compile_q( w3, "if NOT DesktopDemented\n" );
			m.push_back( Modif{ j[d].pos, 0, w3.o } );
			Ecrit w4; w4.eol(); compile_q( w4, "endif" );
			m.push_back( Modif{ j[f].pos, 0, w4.o } );
			++nb;
		}
		VLOG( "MUS", "pause menu: %d items hidden in Demented", nb );
		Ecrit w2; w2.eol(); compile_q( w2, s_demented_scripts ); compile_q( w2, s_th3_rules ); compile_q( w2, s_th1_rules ); compile_q( w2, s_daynight_scripts );
		m.push_back( Modif{ j.back().pos, 0, w2.o } );
		VLOG( "MUS", "pause menu: Demented items added" );
		return;
	}
}

// Controls menu (Marcus 2026-11-13): "No Air Shuffles" and "No Flips/Rolls"
// in Common and in Player 1 in a level (the story pause menu's merged
// page), after No Walking, laid out like the game's own on/off items.
// DesktopControlOpt keeps them in thug_controls.txt. Items a mode forces
// on (PS4 career: flips/rolls, wallplants, No Walking) are removed.
static const char *s_controls_scripts =
	"script desktop_controls_items\n"
	"show = 0\n"
	"if ( <controller_number> = -1 )\n"
	"show = 1\n"
	"endif\n"
	"if ( <controller_number> = 1 )\n"
	"if NOT LevelIs load_skateshop\n"
	"show = 1\n"
	"endif\n"
	"endif\n"
	"if ( <show> = 1 )\n"
	"theme_menu_add_item { text = \"No Air Shuffles\" id = menu_desktop_noshuffle focus_script = controller_config_focus unfocus_script = controller_config_unfocus pad_choose_script = nullscript }\n"
	"theme_menu_add_item { text = \"No Flips/Rolls\" id = menu_desktop_noflips focus_script = controller_config_focus unfocus_script = controller_config_unfocus pad_choose_script = nullscript }\n"
	"theme_menu_add_item { text = \"No Wallplants\" id = menu_desktop_nowallplant focus_script = controller_config_focus unfocus_script = controller_config_unfocus pad_choose_script = nullscript }\n"
	"endif\n"
	"endscript\n"
	"script desktop_controls_values\n"
	"if NOT ScreenElementExists id = menu_desktop_noshuffle\n"
	"return\n"
	"endif\n"
	"FormatText ChecksumName = text_color \"%i_UNHIGHLIGHTED_TEXT_COLOR\" i = ( THEME_COLOR_PREFIXES [ current_theme_prefix ] )\n"
	"desktop_controls_value parent = menu_desktop_noshuffle vid = menu_desktop_noshuffle_value o = 0 text_color = <text_color>\n"
	"desktop_controls_value parent = menu_desktop_noflips vid = menu_desktop_noflips_value o = 1 text_color = <text_color>\n"
	"desktop_controls_value parent = menu_desktop_nowallplant vid = menu_desktop_nowallplant_value o = 2 text_color = <text_color>\n"
	"if DesktopControlOpt i = 3 forced\n"
	"if ScreenElementExists id = menu_walking\n"
	"DestroyScreenElement id = menu_walking\n"
	"endif\n"
	"endif\n"
	"endscript\n"
	"script desktop_controls_value\n"
	"if DesktopControlOpt i = <o> forced\n"
	"DestroyScreenElement id = <parent>\n"
	"return\n"
	"endif\n"
	"if DesktopControlOpt i = <o>\n"
	"v = \"on\"\n"
	"else\n"
	"v = \"off\"\n"
	"endif\n"
	"CreateScreenElement { type = TextElement parent = <parent> id = <vid> font = small just = [ center top ] pos = (142,-17) text = <v> rgba = <text_color> }\n"
	"CreateScreenElement { type = SpriteElement parent = <parent> texture = left_arrow rgba = [ 128 128 128 0 ] pos = (122,-17) just = [ right top ] scale = 0.75 }\n"
	"CreateScreenElement { type = SpriteElement parent = <parent> texture = right_arrow rgba = [ 128 128 128 0 ] pos = (162,-17) just = [ left top ] scale = 0.75 }\n"
	"SetScreenElementProps { id = <parent> event_handlers = [ { pad_left desktop_controls_change params = { o = <o> vid = <vid> left } } { pad_right desktop_controls_change params = { o = <o> vid = <vid> } } ] replace_handlers }\n"
	"endscript\n"
	"script desktop_controls_change\n"
	"if DesktopControlOpt i = <o> toggle\n"
	"SetScreenElementProps id = <vid> text = \"on\"\n"
	"else\n"
	"SetScreenElementProps id = <vid> text = \"off\"\n"
	"endif\n"
	"GetTags\n"
	"if GotParam left\n"
	"RunScriptOnScreenElement id = { <id> child = 5 } menu_blink_arrow\n"
	"else\n"
	"RunScriptOnScreenElement id = { <id> child = 6 } menu_blink_arrow\n"
	"endif\n"
	"generic_menu_pad_choose_sound\n"
	"TemporarilyDisableInput time = 100\n"
	"endscript\n";

static void patch_controls( const unsigned char *qb, const std::vector<Jeton> &j, std::vector<Modif> &m )
{
	const uint32_t n = crc( "create_controller_config_menu" ), id = crc( "id" ), done = crc( "menu_done" ),
		gotparam = crc( "GotParam" ), fin_menu = crc( "finish_themed_sub_menu" );
	for( size_t k = 0; k + 1 < j.size(); ++k )
	{
		if( qb[j[k].pos] != T_SCRIPT || !est_nom( qb, j[k + 1], n )) continue;
		size_t e = k + 2, a = 0, b = 0;
		for( ; e + 2 < j.size() && qb[j[e].pos] != T_ENDSCRIPT; ++e )
		{
			if( !a && est_nom( qb, j[e], id ) && qb[j[e + 1].pos] == T_EGAL && est_nom( qb, j[e + 2], done )) a = e;
			if( !b && est_nom( qb, j[e], fin_menu )) b = e;
		}
		if( !a || !b ) { VLOG( "MUS", "controls menu: not found" ); return; }
		while( a > k && !est_nom( qb, j[a], gotparam )) --a;	// if GotParam from_options (the Done item)
		if( a <= k + 1 ) { VLOG( "MUS", "controls menu: Done not found" ); return; }
		Ecrit w0; compile_q( w0, s_controls_scripts );
		m.push_back( Modif{ j[k].pos, 0, w0.o } );
		Ecrit w1; compile_q( w1, "desktop_controls_items controller_number = <controller_number>\n" );
		m.push_back( Modif{ j[a - 1].pos, 0, w1.o } );
		Ecrit w2; compile_q( w2, "desktop_controls_values\n" );
		m.push_back( Modif{ j[b].pos, 0, w2.o } );
		VLOG( "MUS", "controls menu: No Air Shuffles / No Flips / No Wallplants added" );
		return;
	}
}

// Main menu Options: no "MTX Teaser" (Marcus). Each options_motox item is
// wrapped in "if IsPS2", which is false on desktop.
static void patch_sans_mtx( const unsigned char *qb, const std::vector<Jeton> &j, std::vector<Modif> &m )
{
	const uint32_t id = crc( "id" ), motox = crc( "options_motox" ), add = crc( "theme_menu_add_item" );
	int nb = 0;
	for( size_t e = 1; e + 2 < j.size(); ++e )
	{
		if( !( est_nom( qb, j[e], id ) && qb[j[e + 1].pos] == T_EGAL && est_nom( qb, j[e + 2], motox ))) continue;
		size_t d = e;
		while( d > 0 && !est_nom( qb, j[d], add ) && qb[j[d].pos] != T_ENDSCRIPT ) --d;
		if( !est_nom( qb, j[d], add )) continue;
		size_t g = d + 1;
		while( g < j.size() && qb[j[g].pos] != T_STRUCT ) ++g;
		int n = 0;
		size_t f = 0;
		for( ; g < j.size(); ++g )
		{
			if( qb[j[g].pos] == T_STRUCT ) ++n;
			else if( qb[j[g].pos] == T_FSTRUCT && --n == 0 ) { f = g + 1; break; }
		}
		if( !f || f >= j.size() ) continue;
		Ecrit w1; compile_q( w1, "if IsPS2\n" );
		m.push_back( Modif{ j[d].pos, 0, w1.o } );
		Ecrit w2; w2.eol(); compile_q( w2, "endif" );
		m.push_back( Modif{ j[f].pos, 0, w2.o } );
		++nb;
	}
	VLOG( "MUS", "main menu: %d MTX items hidden", nb );
}

// Main menu (levels\\mainmenu\\mainmenu_scripts.qb): "Quit Game" under
// Options, closing the game through DesktopQuitGame.
static void patch_quitter( const unsigned char *qb, const std::vector<Jeton> &j, std::vector<Modif> &m )
{
	const uint32_t n = crc( "create_main_menu" ), cible = crc( "attract_container" ), cree = crc( "CreateScreenElement" );
	for( size_t k = 0; k + 1 < j.size(); ++k )
	{
		if( qb[j[k].pos] != T_SCRIPT || !est_nom( qb, j[k + 1], n )) continue;
		size_t b = k + 2;
		while( b < j.size() && qb[j[b].pos] != T_ENDSCRIPT && !est_nom( qb, j[b], cible )) ++b;
		if( b >= j.size() || qb[j[b].pos] == T_ENDSCRIPT ) return;
		while( b > k && !est_nom( qb, j[b], cree )) --b;
		if( b == k ) return;
		Ecrit w1; compile_q( w1, "script desktop_quit_game\nDesktopQuitGame\nendscript\n" );
		m.push_back( Modif{ j[k].pos, 0, w1.o } );
		Ecrit w2; compile_q( w2, "make_main_menu_item { text = \"Quit Game\" id = menu_desktop_quit pad_choose_script = desktop_quit_game focus_params = { attract_timer } }\n" );
		m.push_back( Modif{ j[b].pos, 0, w2.o } );
		VLOG( "MUS", "main menu: Quit Game added" );
		return;
	}
}

// Main menu Options (create_setup_options_menu): "Build Portraits" before
// Credits. It clears the menu, poses every skater in turn for the portrait
// camera (desktop_portraits.cpp) and brings the menu back when done.
static const char *s_portrait_scripts =
	"script desktop_build_portraits\n"
	"if ScreenElementExists id = current_menu_anchor\n"
	"DestroyScreenElement id = current_menu_anchor\n"
	"endif\n"
	"KillSpawnedScript name = skaterDoOptionsTricks\n"
	"Change in_options_menu = 0\n"
	"select_skater_get_current_skater_name\n"
	"if NOT DesktopBuildPortraits restore = <current_skater> <...>\n"
	"launch_setup_options_menu\n"
	"desktop_toast text = \"No new skaters\"\n"
	"endif\n"
	"endscript\n"
	"script desktop_portrait_pose\n"
	"SelectCurrentSkater name = <name>\n"
	"GetCurrentSkaterProfileIndex\n"
	"RefreshSkaterModel profile = <currentSkaterProfileIndex> skater = 0 no_board = no_board\n"
	"MakeSkaterGoto SkateshopAI params = { }\n"
	"skater : SwitchOffBoard\n"
	"endscript\n"
	// a few frames later (desktop_portraits.cpp): Gene, Iron Man and THUD
	// have their own entrance in SkateshopAI; everyone stands in the idle
	"script desktop_portrait_idle\n"
	"KillSpawnedScript name = wait_start_kill_ironman_dust\n"
	"kill name = manhole_cover_smoke\n"
	"kill name = Gene_Simmons_pyro\n"
	"kill name = Gene_Simmons_pyro01\n"
	"kill name = Iron_Man_Dust_1\n"
	"skater : unhide\n"
	"skater : PlayAnim Anim = Ped_M_Idle1 BlendPeriod = 0\n"
	"skater : CancelRotateDisplay\n"
	"skater : Obj_SetLightAmbientColor r = 73 g = 70 b = 80\n"
	"skater : Obj_SetLightDiffuseColor Index = 0 r = 110 g = 125 b = 155\n"
	"skater : Obj_SetLightDiffuseColor Index = 1 r = 10 g = 3 b = 5\n"
	"skater : Obj_SetLightDirection Index = 0 heading = skater_select_light0_heading pitch = 350\n"
	"skater : Obj_SetLightDirection Index = 1 heading = skater_select_light1_heading pitch = 270\n"
	"endscript\n"
	"script desktop_portrait_progress\n"
	"if ScreenElementExists id = desktop_portrait_text\n"
	"SetScreenElementProps id = desktop_portrait_text text = <text>\n"
	"else\n"
	"CreateScreenElement { Type = TextElement parent = root_window id = desktop_portrait_text font = small text = <text> pos = (620,440) just = [ right bottom ] scale = 0.8 rgba = [ 128 128 128 128 ] z_priority = 100 }\n"
	"endif\n"
	"endscript\n"
	"script desktop_portrait_done\n"
	"if ScreenElementExists id = desktop_portrait_text\n"
	"DestroyScreenElement id = desktop_portrait_text\n"
	"endif\n"
	"launch_setup_options_menu\n"
	"desktop_toast text = <text>\n"
	"endscript\n";

// Options > Extra Games (retro_frontend.cpp): the PS1 discs in
// roms\PlayStation, played inside THUG's window. Laid out like Interface
// Themes (scrolling box with arrows) over Control Setup's background and
// joystick (Marcus). A dialog says how to come back before each start.
static const char *s_extra_games_scripts =
	"script desktop_extra_games_menu\n"
	"if ScreenElementExists id = current_menu_anchor\n"
	"DestroyScreenElement id = current_menu_anchor\n"
	"endif\n"
	"FormatText ChecksumName = title_icon \"%i_control\" i = ( THEME_PREFIXES [ current_theme_prefix ] )\n"
	"make_new_themed_scrolling_menu title = \"EXTRA GAMES\" title_icon = <title_icon>\n"
	"build_top_and_bottom_blocks\n"
	"make_mainmenu_3d_plane\n"
	"change joystick_pushed = 0\n"
	"control_options_graphic\n"
	"SetScreenElementProps { id = sub_vmenu event_handlers = [ { pad_up animate_joystick params = { dir = up } } { pad_down animate_joystick params = { dir = down } } ] }\n"
	"SetScreenElementProps { id = sub_menu event_handlers = [ { pad_back generic_menu_pad_back params = { callback = launch_setup_options_menu } } ] }\n"
	"kill_start_key_binding\n"
	"if NOT DesktopAddExtraGames\n"
	"theme_menu_add_item text = \"No discs in roms PlayStation\" id = desktop_xg_none centered = 1 no_bg = no_bg scale = 0.85\n"
	"endif\n"
	"finish_themed_scrolling_menu\n"
	"if GotParam focus_id\n"
	"FireEvent type = focus target = sub_vmenu data = { child_id = <focus_id> }\n"
	"endif\n"
	"endscript\n"
	"script desktop_extra_game_item\n"
	"theme_menu_add_item text = <display_name> id = <item_id> centered = 1 no_bg = no_bg highlight_bar_scale = (2.3,0.7) scale = 0.85 pad_choose_script = desktop_extra_game_play pad_choose_params = { file = <file> focus_id = <item_id> }\n"
	"endscript\n"
	"script desktop_extra_game_play\n"
	"if ScreenElementExists id = current_menu_anchor\n"
	"DestroyScreenElement id = current_menu_anchor\n"
	"endif\n"
	"create_dialog_box { title = \"EXTRA GAMES\" title_font = testtitle "
	"text = \"To come back to THUG, hold L1+R1+L2+R2+L3+R3 for 3 seconds, or hold Esc.\" "
	"pos = (320,240) just = [ center center ] text_rgba = [ 88 105 112 128 ] text_dims = (330,0) line_spacing = 0.85 "
	"buttons = [ { font = small text = \"OK\" pad_choose_script = desktop_extra_game_run pad_choose_params = { file = <file> focus_id = <focus_id> } } ] delay_input }\n"
	"endscript\n"
	"script desktop_extra_game_run\n"
	"dialog_box_exit\n"
	"if NOT DesktopPlayExtraGame <...>\n"
	"desktop_toast text = \"Could not start it: see thug.log\"\n"
	"endif\n"
	"desktop_extra_games_menu focus_id = <focus_id>\n"
	"endscript\n";

static void patch_portraits_menu( const unsigned char *qb, const std::vector<Jeton> &j, std::vector<Modif> &m )
{
	const uint32_t n = crc( "create_setup_options_menu" ), cible = crc( "options_credits" ), item = crc( "theme_menu_add_item" );
	for( size_t k = 0; k + 1 < j.size(); ++k )
	{
		if( qb[j[k].pos] != T_SCRIPT || !est_nom( qb, j[k + 1], n )) continue;
		size_t b = k + 2;
		while( b < j.size() && qb[j[b].pos] != T_ENDSCRIPT && !est_nom( qb, j[b], cible )) ++b;
		if( b >= j.size() || qb[j[b].pos] == T_ENDSCRIPT ) { VLOG( "MUS", "options menu: Credits not found" ); return; }
		while( b > k && !est_nom( qb, j[b], item )) --b;
		if( b == k ) return;
		Ecrit w1; compile_q( w1, s_portrait_scripts ); compile_q( w1, s_extra_games_scripts );
		m.push_back( Modif{ j[k].pos, 0, w1.o } );
		Ecrit w2; compile_q( w2,
			"theme_menu_add_item { text = \"Extra Games\" id = options_desktop_extra_games pad_choose_script = options_menu_exit pad_choose_params = { new_menu_script = desktop_extra_games_menu } centered no_bg }\n"
			"theme_menu_add_item { text = \"Build New Portraits\" id = options_desktop_portraits pad_choose_script = desktop_build_portraits centered no_bg }\n"
			"theme_menu_add_item { text = \"Rebuild All Portraits\" id = options_desktop_portraits_all pad_choose_script = desktop_build_portraits pad_choose_params = { all } centered no_bg }\n" );
		m.push_back( Modif{ j[b].pos, 0, w2.o } );
		VLOG( "MUS", "options menu: Build Portraits added" );
		return;
	}
}

// Skater select head strip: a built portrait replaces SS_<first_name>.
static void patch_portraits_select( const unsigned char *qb, const std::vector<Jeton> &j, std::vector<Modif> &m )
{
	const uint32_t n = crc( "select_skater_menu_add_hmenu_items" ), ft = crc( "FormatText" ), hs = crc( "headshot" );
	for( size_t k = 0; k + 1 < j.size(); ++k )
	{
		if( qb[j[k].pos] != T_SCRIPT || !est_nom( qb, j[k + 1], n )) continue;
		int nb = 0;
		for( size_t b = k + 2; b + 3 < j.size() && qb[j[b].pos] != T_ENDSCRIPT; ++b )
		{
			if( !est_nom( qb, j[b], ft ) || !est_nom( qb, j[b + 3], hs )) continue;
			size_t f = b;
			while( f < j.size() && qb[j[f].pos] != T_EOL && qb[j[f].pos] != T_EOLNUM ) ++f;
			if( f >= j.size()) break;
			Ecrit w; compile_q( w, "DesktopPortrait name = <name>\n" );
			m.push_back( Modif{ j[f].pos + j[f].taille, 0, w.o } );
			++nb;
			b = f;
		}
		// The created skater's ss_cas: DesktopPortrait name = custom puts the
		// built portrait over that picture, before its element is made.
		const uint32_t cas = crc( "ss_cas" ), cree = crc( "CreateScreenElement" );
		for( size_t b = k + 2; b < j.size() && qb[j[b].pos] != T_ENDSCRIPT; ++b )
		{
			if( !est_nom( qb, j[b], cas )) continue;
			size_t d = b;
			while( d > k && !est_nom( qb, j[d], cree )) --d;
			if( d == k ) break;
			Ecrit w; compile_q( w, "DesktopPortrait name = custom\n" );
			m.push_back( Modif{ j[d].pos, 0, w.o } );
			++nb;
			break;
		}
		VLOG( "MUS", "skater select: %d portrait hooks", nb );
		return;
	}
}

// Story Mode menu (create_career_options_menu, skateshop.qb): the Pro Skater
// 1-4 careers listed greyed out (not ported yet) above an Underground label,
// ahead of THUG's own Level Select / Continue / Start New / Load items.
static bool niveau_installe( const char *dossier );
static void patch_histoire( const unsigned char *qb, const std::vector<Jeton> &j, std::vector<Modif> &m )
{
	const uint32_t n = crc( "create_career_options_menu" ), item = crc( "make_main_menu_item" );
	for( size_t k = 0; k + 1 < j.size(); ++k )
	{
		if( qb[j[k].pos] != T_SCRIPT || !est_nom( qb, j[k + 1], n )) continue;
		size_t b = k + 2;
		while( b < j.size() && qb[j[b].pos] != T_ENDSCRIPT && !est_nom( qb, j[b], item )) ++b;
		if( b >= j.size() || qb[j[b].pos] == T_ENDSCRIPT ) return;
		while( b > k && qb[j[b].pos] != 37 ) --b;	// the 'if NOT cd' around Level Select
		if( b == k ) return;
		// The Story Mode menu (Marcus 2026-11-30): from the main menu it lists
		// the games, PRO SKATER 1-4 and UNDERGROUND; each opens its own
		// CAREER OPTIONS (desktop_game 1-5). Underground's are THUG's own
		// Level Select / Continue / Start New / Load; every other way back
		// into this menu (difficulty menu, skater select...) lands there.
		// Pro Skater 1-3: greyed for now. Pro Skater 4: Play Career, then the
		// skater select, then Play Career (desktop_th4_glue.cpp).
		const bool th4 = niveau_installe( "Sch" );
		const bool th3 = niveau_installe( "rt_found" );
		const bool th1 = niveau_installe( "rt_ware" );
		Ecrit w0;
		compile_q( w0,
			// headless level tests (desktop_extras_glue.cpp DesktopAutoLevelUpdate)
			"script desktop_autolevel\n"
			"SetGameType freeskate\n"
			"SetCurrentGameType\n"
			"change_level level = <level>\n"
			"endscript\n"
			// headless test only (THUG_PS3_TEST): a scripted goal through
			// ReTHAWed's hook, five valves through THUG's collect script,
			// then the skater onto the letter S
			"script desktop_th3_selfcreate_test\n"
			"Create Name = TRG_Ped_BucketOp_Norm\n"
			"Die\n"
			"endscript\n"
			// Foundry through THPS3's own scripts (Foundry level thread)
			"script desktop_th3_foundtest\n"
			"printf \"PS3 TEST start\"\n"
			// Foundry through THPS3's own triggers: the bucket rails' gap
			// script, the five valve rails' gap scripts, the foreman's box
			"if ScriptExists CJR_Foun_Fire_Bucket_Scripts\n"
			"printf \"PS3 TEST bucket\"\n"
			"CJR_Foun_Fire_Bucket_Scripts\n"
			"wait 25 seconds\n"
			"printf \"PS3 TEST valves\"\n"
			"CJR_Foun_ValveA_Trigger\n"
			"wait 1 second\n"
			"CJR_Foun_ValveB_Trigger\n"
			"wait 1 second\n"
			"CJR_Foun_ValveC_Trigger\n"
			"wait 1 second\n"
			"CJR_Foun_ValveD_Trigger\n"
			"wait 1 second\n"
			"CJR_Foun_ValveE_Trigger\n"
			"wait 12 seconds\n"
			"printf \"PS3 TEST soak\"\n"
			"CJR_Foun_Fire_Soaker_Scripts\n"
			"wait 20 seconds\n"
			"endif\n"
			// the letters and the tape: the skater onto each
			"printf \"PS3 TEST letters\"\n"
			"skater : Obj_MoveToNode name = TRG_Goal_LetterC_S\n"
			"wait 1 second\n"
			"skater : Obj_MoveToNode name = TRG_Goal_LetterC_K\n"
			"wait 1 second\n"
			"skater : Obj_MoveToNode name = TRG_Goal_LetterC_A\n"
			"wait 1 second\n"
			"skater : Obj_MoveToNode name = TRG_Goal_LetterC_T\n"
			"wait 1 second\n"
			"skater : Obj_MoveToNode name = TRG_Goal_LetterC_E\n"
			"wait 1 second\n"
			// the trickspot: TC's Rail's gap script, a 50-50 in the combo, landing
			"printf \"PS3 TEST trickspot\"\n"
			"skater : CJR_Foun_RailTrickGap\n"
			"skater : CJR_Foun_PipeTrickGap\n"
			"skater : SetTrickName \"FS 50-50\"\n"
			"skater : SetTrickScore 100\n"
			"skater : Display\n"
			"skater : SetTrickName \"Cannonball\"\n"
			"skater : SetTrickScore 100\n"
			"skater : Display\n"
			"skater : CheckGapTricks\n"
			"skater : ClearGapTricks\n"
			"wait 2 seconds\n"
			// the tape at THPS3's spot, then a 70,000 point combo (High/Pro/Sick)
			"printf \"PS3 TEST tape\"\n"
			"skater : Obj_SetPosition position = (-4060.66,429.001,243.578)\n"
			"wait 2 seconds\n"
			// the molten tub (THPS3: SK3_KillSkater, back at a restart)
			"printf \"PS3 TEST molten\"\n"
			"skater : Obj_SetPosition position = (-4060.67,-190,-565.285)\n"
			"skater : FounMolten_Liquid_02Script\n"
			"wait 5 seconds\n"
			"printf \"PS3 TEST scores\"\n"
			"skater : SetTrickName \"Kickflip\"\n"
			"skater : SetTrickScore 35000\n"
			"skater : Display\n"
			"skater : SetTrickName \"Heelflip\"\n"
			"skater : SetTrickScore 100\n"
			"skater : Display\n"
			"wait 2 seconds\n"
			"printf \"PS3 TEST done\"\n"
			"endscript\n"
			// THPS3 moved the skater out of its cutscene cameras' way and back
			"script TeleportSkaterUp\n"
			"skater : Hide\n"
			"endscript\n"
			"script TeleportSkaterDown\n"
			"skater : Unhide\n"
			"endscript\n"
			// headless test only (THUG_PS3_TEST, Suburbia): THPS3's own goal scripts
			"script desktop_th3_subtest_at\n"
			"if ObjectExists id = <id>\n"
			"<id> : Obj_GetPosition\n"
			"skater : Obj_SetPosition position = <pos>\n"
			"printf \"PS3 SUB at %a .\" a = <id>\n"
			"else\n"
			"printf \"PS3 SUB missing %a .\" a = <id>\n"
			"endif\n"
			"wait 20 gameframes\n"
			"endscript\n"
			"script desktop_th3_subtest_drop\n"
			"<id> : Obj_GetPosition\n"
			"skater : Obj_SetPosition position = ( <pos> + (0,60,0) )\n"
			"wait 90 gameframes\n"
			"skater : Obj_GetPosition\n"
			"printf \"PS3 SUB drop %a: skater now %b .\" a = <id> b = <pos>\n"
			"endscript\n"
			"script desktop_th3_subtest\n"
			"printf \"PS3 SUB run on .\"\n"
			"desktop_th3_subtest_drop id = TRGP_GoToHell\n"
			"desktop_th3_subtest_drop id = SUB_HellBox\n"
			"if IsAlive name = SUB_Status\n"
			"printf \"PS3 SUB status alive .\"\n"
			"endif\n"
			"if IsAlive name = SUB_Branch01\n"
			"printf \"PS3 SUB branch01 alive .\"\n"
			"endif\n"
			"SubSUB_Branch01Script\n"
			"SubSUB_Branch02Script\n"
			"SubSUB_Branch03Script\n"
			"SubSUB_Branch04Script\n"
			"wait 100 gameframes\n"
			"if IsAlive name = SUB_Status\n"
			"printf \"PS3 SUB status alive after .\"\n"
			"endif\n"
			"desktop_th3_subtest_at id = PUMPKIN_01\n"
			"desktop_th3_subtest_at id = PUMPKIN_02\n"
			"desktop_th3_subtest_at id = PUMPKIN_03\n"
			"desktop_th3_subtest_at id = PUMPKIN_04\n"
			"desktop_th3_subtest_at id = PUMPKIN_05\n"
			"desktop_th3_subtest_at id = SUB_Axe\n"
			"desktop_th3_subtest_at id = TRG_Ped_ThinMan\n"
			"wait 300 gameframes\n"
			"desktop_th3_subtest_at id = TRG_Ped_ThinMan_Axe\n"
			"printf \"PS3 SUB branches .\"\n"
			"SubSUB_Branch01Script\n"
			"SubSUB_Branch02Script\n"
			"SubSUB_Branch03Script\n"
			"SubSUB_Branch04Script\n"
			"wait 200 gameframes\n"
			"printf \"PS3 SUB done .\"\n"
			"endscript\n"
			// headless test only (THUG_PS3_TEST, Canada): each goal through THPS3's own chain
			"script desktop_th3_selftest_can_exists\n"
			"if ObjectExists id = <id>\n"
			"printf \"PS3 TEST can: %a exists\" a = <id>\n"
			"else\n"
			"printf \"PS3 TEST can: %a MISSING\" a = <id>\n"
			"endif\n"
			"endscript\n"
			"script desktop_th3_selftest_can\n"
			"desktop_th3_selftest_can_exists id = TRG_Ped_Tongue_Stuck01\n"
			"desktop_th3_selftest_can_exists id = TRG_Snowball_Bully01\n"
			"desktop_th3_selftest_can_exists id = TRG_Snowball_Victim01\n"
			"desktop_th3_selftest_can_exists id = TRG_Grommet_Counter\n"
			"desktop_th3_selftest_can_exists id = TRG_Conc_Park_Bully02\n"
			"desktop_th3_selftest_can_exists id = Wild_Pine_Tree_With_Snow\n"
			"printf \"PS3 TEST can: Chuck\"\n"
			"TRG_Ped_Tongue_Stuck01 : Obj_GetPosition\n"
			"skater : Obj_SetPosition position = <pos>\n"
			"wait 60 frames\n"
			"printf \"PS3 TEST can: bully (tree script)\"\n"
			"skater : Obj_SetPosition position = (3150,-360,7300)\n"
			"wait 90 frames\n"
			"desktop_th3_selftest_can_exists id = TRG_Snowball_Bully01\n"
			"desktop_th3_selftest_can_exists id = TRG_Snowball_Victim01\n"
			"if IsAlive name = TRG_Snowball_Victim01\n"
			"printf \"PS3 TEST can: victim alive\"\n"
			"endif\n"
			"if QueryFlag FLAG_AJC_CAN_GOAL_SNOW_ON_BULLY name = TRG_Snowball_Victim01\n"
			"printf \"PS3 TEST can: victim flag SET (dump skipped)\"\n"
			"endif\n"
			"if IsAlive name = TRG_Snowball_Bully01\n"
			"printf \"PS3 TEST can: bully alive\"\n"
			"endif\n"
			"if InMultiplayerGame\n"
			"printf \"PS3 TEST can: multiplayer?!\"\n"
			"endif\n"
			"CanWild_Pine_Tree_With_SnowScript\n"
			"wait 600 frames\n"
			"printf \"PS3 TEST can: grommets\"\n"
			"begin\n"
			"SendException EXCEPTION_GROMMET_IMPRESSED name = TRG_Grommet_Counter\n"
			"wait 50 frames\n"
			"repeat 5\n"
			"printf \"PS3 TEST can: trickspots\"\n"
			"skater : AJC_Can_Script_Around_The_Horn\n"
			"skater : AJC_Can_Script_Vert_Gap\n"
			// (those only start the gap trick: the rig can't do the Nosegrind)
			"Got_TrickSpot\n"
			"printf \"PS3 TEST can: letters\"\n"
			"skater : Obj_MoveToNode name = TRG_Goal_LetterC_S\n"
			"wait 10 frames\n"
			"skater : Obj_MoveToNode name = TRG_Goal_LetterC_K\n"
			"wait 10 frames\n"
			"skater : Obj_MoveToNode name = TRG_Goal_LetterC_A\n"
			"wait 10 frames\n"
			"skater : Obj_MoveToNode name = TRG_Goal_LetterC_T\n"
			"wait 10 frames\n"
			"skater : Obj_MoveToNode name = TRG_Goal_LetterC_E\n"
			"wait 10 frames\n"
			"skater : Obj_SetPosition position = (5777.41,504.17,7354.06)\n"
			"wait 1 second\n"
			"printf \"PS3 TEST can: done\"\n"
			"endscript\n"
			"script desktop_th3_selftest_ship\n"
			"printf \"PS3 TEST ship goals on\"\n"
			"wait 2 seconds\n"
			// Impress the Neversoft Girls: each girl's own praise script
			// (as after a landed combo), counted by TRG_Counter. THPS3 only
			// keeps the girls of the skater's part of the ship alive
			// (BDJ_SHP_Show*/Hide* bubbles), so show her part first.
			"BDJ_SHP_ShowTop\n"
			"wait 1 gameframe\n"
			"TRG_NeversoftGirl01 : Obj_SwitchScript ImpressPed_Praise params = { ChickParams MinPropsScoreLanding2 = -1 MyWait = 1 MyFlag = LEVEL_FLAG_PED_1_IMPRESSED }\n"
			"wait 2 seconds\n"
			"BDJ_SHP_ShowFront\n"
			"wait 1 gameframe\n"
			"TRG_NeversoftGirl02 : Obj_SwitchScript ImpressPed_Praise params = { ChickParams MinPropsScoreLanding2 = -1 MyWait = 1 MyFlag = LEVEL_FLAG_PED_2_IMPRESSED }\n"
			"wait 2 seconds\n"
			"BDJ_SHP_ShowFront\n"
			"wait 1 gameframe\n"
			"TRG_NeversoftGirl03 : Obj_SwitchScript ImpressPed_Praise params = { ChickParams MinPropsScoreLanding2 = -1 MyWait = 1 MyFlag = LEVEL_FLAG_PED_3_IMPRESSED }\n"
			"wait 2 seconds\n"
			"BDJ_SHP_ShowRight\n"
			"wait 1 gameframe\n"
			"TRG_NeversoftGirl04 : Obj_SwitchScript ImpressPed_Praise params = { ChickParams MinPropsScoreLanding2 = -1 MyWait = 1 MyFlag = LEVEL_FLAG_PED_4_IMPRESSED }\n"
			"wait 2 seconds\n"
			"BDJ_SHP_ShowLeft\n"
			"wait 1 gameframe\n"
			"TRG_NeversoftGirl05 : Obj_SwitchScript ImpressPed_Praise params = { ChickParams MinPropsScoreLanding2 = -1 MyWait = 1 MyFlag = LEVEL_FLAG_PED_5_IMPRESSED }\n"
			"wait 2 seconds\n"
			"BDJ_SHP_ShowBack\n"
			"wait 1 gameframe\n"
			"TRG_NeversoftGirl06 : Obj_SwitchScript ImpressPed_Praise params = { ChickParams MinPropsScoreLanding2 = -1 MyWait = 1 MyFlag = LEVEL_FLAG_PED_6_IMPRESSED }\n"
			"wait 2 seconds\n"
			"BDJ_SHP_ShowBack\n"
			"wait 1 gameframe\n"
			"TRG_NeversoftGirl07 : Obj_SwitchScript ImpressPed_Praise params = { ChickParams MinPropsScoreLanding2 = -1 MyWait = 1 MyFlag = LEVEL_FLAG_PED_7_IMPRESSED }\n"
			"wait 3 seconds\n"
			// Raise the Ferry: the power box trigger's script, cutscene and all
			"printf \"PS3 TEST ship ferry\"\n"
			"skater : Obj_SpawnScript BDJ_SHP_PowerBoxA\n"
			"wait 10 seconds\n"
			// Trash the Museum: both wires snapped, then the prop cutscene
			"printf \"PS3 TEST ship museum\"\n"
			"skater : Obj_SpawnScript BDJ_SHP_TriggerPropLogicA\n"
			"wait 2 seconds\n"
			"skater : Obj_SpawnScript BDJ_SHP_TriggerPropLogicB\n"
			"wait 30 seconds\n"
			"endscript\n"
			"script desktop_th3_selftest\n"
			// Cruise Ship: each scripted goal through the level's own
			// scripts once the run is on (the goals won show as [PS3] lines)
			"if ScriptExists BDJ_SHP_PowerBoxA\n"
			"printf \"PS3 TEST ship start\"\n"
			"wait 1 second\n"
			"skater : Obj_GetPosition\n"
			"skater : Obj_SetPosition position = ( <pos> + (0,0,60) )\n"
			"printf \"PS3 TEST ship waiting\"\n"
			"begin\n"
			"if GoalManager_GoalIsActive name = z_crushp_classic_goal_collect2\n"
			"desktop_th3_selftest_ship\n"
			"return\n"
			"endif\n"
			"wait 1 second\n"
			"repeat\n"
			"return\n"
			"endif\n"
			"if ScriptExists ALF_SUB_Status\n"
			"desktop_th3_subtest\n"
			"return\n"
			"endif\n"
			"if ScriptExists AJC_Can_Script_Chuck\n"
			"desktop_th3_selftest_can\n"
			"return\n"
			"endif\n"
			"wait 3 seconds\n"
			"if ScriptExists CJR_Foun_Fire_Bucket_Scripts\n"
			"desktop_th3_foundtest\n"
			"return\n"
			"endif\n"
			// Tokyo: secret area visibility, the mecha sign smasher
			// (career flag), a restart reopening the secret area
			"if ScriptExists JS_Mid_Smasher_CareerOpener\n"
			"printf \"PS3 TEST tok periphery\"\n"
			"JS_Prox_VisInvis_NorthPeriphery inside\n"
			"JS_Prox_VisInvis_SecretArea_X1\n"
			"JS_Prox_VisInvis_SecretArea_X1 inside\n"
			"if DesktopTH3GetFlag flag = TOK_SECRET_AREA_OPEN\n"
			"printf \"PS3 TEST tok secret already open\"\n"
			"endif\n"
			"printf \"PS3 TEST tok smash\"\n"
			"JS_Gap_SmashN\n"
			"wait 15 seconds\n"
			"if DesktopTH3GetFlag flag = TOK_SECRET_AREA_OPEN\n"
			"printf \"PS3 TEST tok secret flag set\"\n"
			"endif\n"
			"printf \"PS3 TEST tok restart\"\n"
			"TokTRG_Restart_SingleScript\n"
			"wait 2 seconds\n"
			"printf \"PS3 TEST tok done\"\n"
			"endif\n"
			// Los Angeles: THPS3's scripted goals through their own scripts,
			// as the player would fire them (gaps, ball stumps)
			"if ScriptExists CPF_LA_QuakeStart2\n"
			"CPF_StartWesternQuake\n"
			"wait 1 second\n"
			"CPF_StartNorthernQuake\n"
			"wait 1 second\n"
			"CPF_StartSouthernQuake\n"
			"wait 1 second\n"
			"CPF_StartEasternQuake\n"
			"wait 20 seconds\n"
			"if IsAlive name = TRG_Quaker\n"
			"DesktopTH3Got goal = 99\n"	// a marker in the log: quake object still alive
			"endif\n"
			"LAPershing_Ball_01Script\n"
			"wait 2 seconds\n"
			"LAPershing_Ball_03Script\n"
			"wait 10 seconds\n"
			"CPF_StopThieves\n"
			"wait 5 seconds\n"
			"return\n"
			"endif\n"
			"if ObjectExists id = TRG_Ped_Soaker\n"
			"TRG_Ped_Soaker : Obj_GetPosition\n"
			"skater : Obj_SetPosition position = ( <pos> + (-60,0,180) )\n"
			"printf \"PS3 TEST ped view\"\n"
			"wait 10 seconds\n"
			"endif\n"
			"if GoalManager_GoalIsActive name = z_found_classic_goal_collect2\n"
			"printf \"PS3 TEST bucket active\"\n"
			"GoalManager_SetGoalFlag name = z_found_classic_goal_collect2 got_1 1\n"
			"endif\n"
			"if GoalManager_GoalExists name = z_found_classic_goal_collect3\n"
			"goal_collect_got_object goal_id = z_found_classic_goal_collect3 flag = got_1\n"
			"goal_collect_got_object goal_id = z_found_classic_goal_collect3 flag = got_2\n"
			"goal_collect_got_object goal_id = z_found_classic_goal_collect3 flag = got_3\n"
			"goal_collect_got_object goal_id = z_found_classic_goal_collect3 flag = got_4\n"
			"goal_collect_got_object goal_id = z_found_classic_goal_collect3 flag = got_5\n"
			"endif\n"
			"wait 3 seconds\n"
			// Foundry only: other levels have no such node (Obj_MoveToNode
			// crashed on the missing node in Tokyo)
			"if ScriptExists CJR_Foun_Fire_Soaker_Scripts\n"
			"skater : Obj_MoveToNode name = TRG_Goal_LetterC_S\n"
			"wait 2 seconds\n"
			// the tape at THPS3's spot, then a 70,000 point combo (High/Pro/Sick)
			"printf \"PS3 TEST tape\"\n"
			"skater : Obj_SetPosition position = (-4060.66,429.001,243.578)\n"
			"wait 2 seconds\n"
			"if SkaterCamAnimFinished skater = 0 name = #130d8db3\n"
			"printf \"PS3 TEST soak cam 1 NOT playing\"\n"
			"else\n"
			"printf \"PS3 TEST soak cam 1 playing\"\n"
			"endif\n"
			"endif\n"
			// Foundry DJ rant twice (Marcus's crash, 2026-12-03)
			"if ScriptExists CJR_Foun_Create_DJ_Talker\n"
			"wait 8 seconds\n"
			"begin\n"
			"if ObjectExists id = TRG_Ped_BucketOp_Norm\n"
			"TRG_Ped_BucketOp_Norm : Obj_GetPosition\n"
			"skater : Obj_SetPosition position = ( <pos> + (40,0,0) )\n"
			"endif\n"
			"printf \"PS3 TEST DJ rant\"\n"
			"CJR_Foun_Create_DJ_Talker\n"
			"wait 1 second\n"
			"TRG_Ped_BucketOp_Rant : Obj_GetPosition\n"
			"skater : Obj_SetPosition position = ( <pos> + (40,0,0) )\n"
			"wait 12 seconds\n"
			"Create Name = TRG_Ped_BucketOp_Norm\n"
			"repeat 3\n"
			"Create Name = TRG_Ped_BucketOp_Norm\n"
			"wait 3 seconds\n"
			"TRG_Ped_BucketOp_Norm : Obj_SpawnScript desktop_th3_selfcreate_test\n"
			"printf \"PS3 TEST DJ rant done\"\n"
			"endif\n"
			// Airport: THPS3's three scripted goals through its own scripts
			"if ScriptExists CPF_AP_LoadingScript\n"
			"wait 2 seconds\n"
			"if IsAlive name = TRG_GO_GotTicket\n"
			"printf \"PS3 TEST ap TRG_GO_GotTicket alive\"\n"
			"else\n"
			"printf \"PS3 TEST ap TRG_GO_GotTicket NOT alive\"\n"
			"endif\n"
			"if IsAlive name = TRG_GO_TerroristCounter\n"
			"printf \"PS3 TEST ap TRG_GO_TerroristCounter alive\"\n"
			"else\n"
			"printf \"PS3 TEST ap TRG_GO_TerroristCounter NOT alive\"\n"
			"endif\n"
			"if IsAlive name = TRG_FlagCounter\n"
			"printf \"PS3 TEST ap TRG_FlagCounter alive\"\n"
			"else\n"
			"printf \"PS3 TEST ap TRG_FlagCounter NOT alive\"\n"
			"endif\n"
			"if IsAlive name = TRG_Ped_Terrorist01\n"
			"printf \"PS3 TEST ap TRG_Ped_Terrorist01 alive\"\n"
			"else\n"
			"printf \"PS3 TEST ap TRG_Ped_Terrorist01 NOT alive\"\n"
			"endif\n"
			"if IsAlive name = TRG_Ped_Terrorist05\n"
			"printf \"PS3 TEST ap TRG_Ped_Terrorist05 alive\"\n"
			"else\n"
			"printf \"PS3 TEST ap TRG_Ped_Terrorist05 NOT alive\"\n"
			"endif\n"
			"if IsAlive name = TRG_Ped_Family01\n"
			"printf \"PS3 TEST ap TRG_Ped_Family01 alive\"\n"
			"else\n"
			"printf \"PS3 TEST ap TRG_Ped_Family01 NOT alive\"\n"
			"endif\n"
			"if IsAlive name = TRG_Ped_TicketAgent\n"
			"printf \"PS3 TEST ap TRG_Ped_TicketAgent alive\"\n"
			"else\n"
			"printf \"PS3 TEST ap TRG_Ped_TicketAgent NOT alive\"\n"
			"endif\n"
			"if IsAlive name = TRG_Ped_StartArea_03\n"
			"printf \"PS3 TEST ap TRG_Ped_StartArea_03 alive\"\n"
			"else\n"
			"printf \"PS3 TEST ap TRG_Ped_StartArea_03 NOT alive\"\n"
			"endif\n"
			"CPF_AP_GotTicket\n"
			"wait 5 frames\n"
			"if QueryFlag GOT_TICKET name = TRG_GO_GotTicket\n"
			"printf \"PS3 TEST ap got the tickets\"\n"
			"endif\n"
			"APTRGP_Create_Terrorists01Script\n"
			"wait 10 frames\n"
			"if IsAlive name = TRG_Ped_Family01\n"
			"printf \"PS3 TEST ap family created\"\n"
			"endif\n"
			"TRG_Ped_Family01 : Obj_GetPosition\n"
			"skater : Obj_SetPosition position = ( <pos> + (5,0,0) )\n"
			"wait 4 seconds\n"
			"printf \"PS3 TEST ap flags\"\n"
			"APTRGP_EndArea_Flag_03Script\n"
			"wait 20 frames\n"
			"APTRGP_EndArea_Flag_05Script\n"
			"wait 20 frames\n"
			"APTRGP_EndArea_Flag_07Script\n"
			"wait 20 frames\n"
			"APTRGP_EndArea_Flag_08Script\n"
			"wait 20 frames\n"
			"APTRGP_EndArea_Flag_09Script\n"
			"wait 20 frames\n"
			"APTRGP_EndArea_Flag_11Script\n"
			"wait 20 frames\n"
			"APTRGP_EndArea_Flag_15Script\n"
			"wait 20 frames\n"
			"APTRGP_EndArea_Flag_17Script\n"
			"wait 20 frames\n"
			"APTRGP_EndArea_Flag_18Script\n"
			"wait 20 frames\n"
			"APTRGP_EndArea_Flag_19Script\n"
			"wait 20 frames\n"
			"wait 2 seconds\n"
			"printf \"PS3 TEST ap pickpockets\"\n"
			"begin\n"
			"SendFlag name = TRG_GO_TerroristCounter AP_TERRORIST_HIT\n"
			"SendFlag name = TRG_GO_TerroristCounter AP_TERROR_HIT\n"
			"wait 20 frames\n"
			"repeat 5\n"
			"wait 3 seconds\n"
			"printf \"PS3 TEST ap done\"\n"
			"endif\n"
			"endscript\n"
			"script desktop_th3_autolevel\n"
			// (the runtime compiler has no default parameters)
			"if NOT GotParam game\n"
			"<game> = 3\n"
			"endif\n"
			"DesktopTH3Career pick game = <game>\n"
			"SetGameType singlesession\n"
			"SetCurrentGameType\n"
			"change_level level = <level>\n"
			"endscript\n"
			"script desktop_th4_career\n"
			"change_gamemode_career\n"
			// this skater's career memory and save (desktop_th4_glue.cpp);
			// th4_level = the level they last played, else College
			"DesktopTH4Career on\n"
			// no THUG story startup menu: it parks the skater (physics
			// paused, out of the world, start key off) and never showed
			"change show_career_startup_menu = 0\n"
			"story_options_change_level level = <th4_level>\n"
			"endscript\n"
			// Pro Skater 3: THPS3's two-minute runs (Single Session) on the
			// THPS3 levels, the career's goals answered in desktop_th3_glue.cpp
			"script desktop_th1_pick\n"
			"DesktopTH3Career pick game = 1\n"
			"change_gamemode_singlesession\n"
			"launch_select_skater_menu\n"
			"endscript\n"
			"script desktop_th3_pick\n"
			"DesktopTH3Career pick game = 3\n"
			"change_gamemode_singlesession\n"
			"launch_select_skater_menu\n"
			"endscript\n"
			"script desktop_th3_options\n"
			"change_gamemode_career\n"
			"create_career_options_menu <...> desktop_game = 3\n"
			"endscript\n"
			"script desktop_th4_pick\n"
			"DesktopTH4Career pick\n"
			"launch_select_skater_menu\n"
			"endscript\n"
			"script desktop_th4_options\n"
			// <...> keeps from_skater_select: create_career_options_menu
			// then runs shadow_skater_script2, which puts the menu skater
			// back (camera, silhouette, board) like THUG's own Back does
			"create_career_options_menu <...> desktop_game = 4\n"
			"endscript\n" );
		m.push_back( Modif{ j[k].pos, 0, w0.o } );
		Ecrit w;
		compile_q( w,
			"if NOT GotParam desktop_game\n"
			"if GotParam change_gamemode\n"
			"<desktop_game> = 0\n"
			"else\n"
			"<desktop_game> = 5\n"
			"endif\n"
			"endif\n"
			"if ( <desktop_game> = 0 )\n"
			"make_main_menu_item { text = \"PRO SKATER 1\" pad_choose_script = career_options_menu_exit pad_choose_params = { new_menu_script = create_career_options_menu desktop_game = 1 } }\n"
			"make_main_menu_item { text = \"PRO SKATER 2\" pad_choose_script = career_options_menu_exit pad_choose_params = { new_menu_script = create_career_options_menu desktop_game = 2 } }\n"
			"make_main_menu_item { text = \"PRO SKATER 3\" pad_choose_script = career_options_menu_exit pad_choose_params = { new_menu_script = create_career_options_menu desktop_game = 3 } }\n"
			"make_main_menu_item { text = \"PRO SKATER 4\" pad_choose_script = career_options_menu_exit pad_choose_params = { new_menu_script = create_career_options_menu desktop_game = 4 } }\n"
			"make_main_menu_item { text = \"UNDERGROUND\" pad_choose_script = career_options_menu_exit pad_choose_params = { new_menu_script = create_career_options_menu desktop_game = 5 } }\n"
			"else\n"
			"build_theme_sub_title title_icon = <title_icon> title = \"CAREER OPTIONS\"\n"
			"SetScreenElementProps { id = career_options_vmenu event_handlers = [ { pad_back generic_menu_pad_back params = { callback = career_options_menu_exit new_menu_script = create_career_options_menu change_gamemode = change_gamemode_career } } ] replace_handlers }\n" );
		compile_q( w, th4
			? "if ( <desktop_game> = 4 )\n"
			  "if DesktopTH4Career any\n"
			  "make_main_menu_item { text = \"Continue Career\" pad_choose_script = career_options_menu_exit pad_choose_params = { new_menu_script = desktop_th4_pick kill_all } }\n"
			  "make_main_menu_item { text = \"Start New Career\" pad_choose_script = desktop_th4_warning pad_choose_params = { title = \"Create New\" next = desktop_th4_new_all how = kill_all } }\n"
			  "make_main_menu_item { text = \"Load Career\" pad_choose_script = desktop_th4_warning pad_choose_params = { title = \"Load Career\" next = desktop_th4_load how = from_career } }\n"
			  "else\n"
			  "make_main_menu_item { text = \"Continue Career\" pad_choose_script = null_script not_focusable = not_focusable }\n"
			  "make_main_menu_item { text = \"Start New Career\" pad_choose_script = career_options_menu_exit pad_choose_params = { new_menu_script = desktop_th4_new_all kill_all } }\n"
			  "make_main_menu_item { text = \"Load Career\" pad_choose_script = career_options_menu_exit pad_choose_params = { new_menu_script = desktop_th4_load from_career } }\n"
			  "endif\n"
			  "endif\n"
			: "if ( <desktop_game> = 4 )\n"
			  "make_main_menu_item { text = \"Play Career\" pad_choose_script = null_script not_focusable = not_focusable }\n"
			  "endif\n" );
		compile_q( w, th1
			? "if ( <desktop_game> = 1 )\n"
			  "make_main_menu_item { text = \"Play Career\" pad_choose_script = career_options_menu_exit pad_choose_params = { new_menu_script = desktop_th1_pick kill_all } }\n"
			  "endif\n"
			: "if ( <desktop_game> = 1 )\n"
			  "make_main_menu_item { text = \"Play Career\" pad_choose_script = null_script not_focusable = not_focusable }\n"
			  "endif\n" );
		compile_q( w, th3
			? "if ( <desktop_game> = 3 )\n"
			  "make_main_menu_item { text = \"Play Career\" pad_choose_script = career_options_menu_exit pad_choose_params = { new_menu_script = desktop_th3_pick kill_all } }\n"
			  "endif\n"
			: "if ( <desktop_game> = 3 )\n"
			  "make_main_menu_item { text = \"Play Career\" pad_choose_script = null_script not_focusable = not_focusable }\n"
			  "endif\n" );
		compile_q( w,
			"if NOT ( <desktop_game> = 1 )\n"
			"if NOT ( <desktop_game> = 3 )\n"
			"if NOT ( <desktop_game> = 4 )\n"
			"if NOT ( <desktop_game> = 5 )\n"
			"make_main_menu_item { text = \"Play Career\" pad_choose_script = null_script not_focusable = not_focusable }\n"
			"endif\n"
			"endif\n"
			"endif\n"
			"endif\n"
			"endif\n"
			"if ( <desktop_game> = 5 )\n" );
		m.push_back( Modif{ j[b].pos, 0, w.o } );
		// ...and THUG's own items end before the closing 'if cd'
		{
			const uint32_t cd = crc( "cd" );
			size_t e = b, fin = 0;
			while( e < j.size() && qb[j[e].pos] != T_ENDSCRIPT ) ++e;
			for( size_t f = b + 1; f + 1 < e; ++f )
				if( qb[j[f].pos] == 37 && est_nom( qb, j[f + 1], cd )) fin = f;
			if( fin )
			{
				Ecrit w2; compile_q( w2, "endif\n" );
				m.push_back( Modif{ j[fin].pos, 0, w2.o } );
			}
			else VLOG( "MUS", "story menu: closing 'if cd' NOT found" );
		}
		VLOG( "MUS", "story menu: games list + career options" );

		return;
	}
}

// Playable peds (desktop): THUG's named peds from profile_ped.qb, as pro
// skaters after the secret ones (skater_index 100 up, so they stay out of
// saves). Each gets its own appearance (the ped's parts plus the ped
// skateboard) and SS_ped as its picture. Peds whose parts aren't in THUG's
// files (THPS4 leftovers in profile_ped.qb) are left out by the generator.
// Generated from scripts\\profile_ped.qb (named peds whose models ship with THUG)
struct PietonJouable { const char *nom, *affiche; int femme; const char *apparence; };
static const PietonJouable s_pietons[] = {
	{ "Ped_Skeezo", "Skeezo", 0, "ped_m_head = { desc_id = Ped_Skeezo_Head } ped_m_torso = { desc_id = Torso_Wht_Tshirt_01 } ped_m_legs = { desc_id = Legs_Cargos_02 } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Ralphie", "Ralphie", 0, "ped_m_head = { desc_id = Ped_Ralph_Head } ped_m_torso = { desc_id = Torso_Wht_Tshirt_03 } ped_m_legs = { desc_id = Legs_Jeans_03 } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Bender", "Bender", 0, "ped_m_head = { desc_id = Ped_Bender_Head } ped_m_torso = { desc_id = Torso_Brn_Tshirt_02 } ped_m_legs = { desc_id = Legs_Jeans_05 } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Jordan", "Jordan", 0, "ped_body = { desc_id = Ped_Jordan } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Eric", "Eric", 0, "ped_body = { desc_id = Eric } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Bum_01", "Bum 1", 0, "ped_body = { desc_id = #45aac045 } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Crackhead_01", "Crackhead 1", 0, "ped_body = { desc_id = #7baacce9 } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Drugdealer_01", "Drugdealer 1", 0, "ped_body = { desc_id = #06842f4e } Stocky_scale_info ped_board = { desc_id = Skateboard }" },
	{ "Ped_Drugdealer_02", "Drugdealer 2", 0, "ped_body = { desc_id = #9f8d7ef4 } scale = (0.9,1.13,0.9) ped_board = { desc_id = Skateboard }" },
	{ "Ped_Drugdealer_03", "Drugdealer 3", 0, "ped_body = { desc_id = #e88a4e62 } ped_board = { desc_id = Skateboard }" },
	{ "Ped_FactoryWorker_01", "FactoryWorker 1", 0, "ped_body = { desc_id = #5c545ca3 } body_shape = Fatman_scale_info ped_board = { desc_id = Skateboard }" },
	{ "Ped_FactoryWorker_02", "FactoryWorker 2", 0, "ped_body = { desc_id = #c55d0d19 } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Security_Train", "Security Train", 0, "ped_body = { desc_id = #b55147e2 } body_shape = Fatman_scale_info ped_board = { desc_id = Skateboard }" },
	{ "Ped_Street_Warrior_01", "Street Warrior 1", 0, "ped_body = { desc_id = #97b4489a } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Street_Warrior_02", "Street Warrior 2", 0, "ped_body = { desc_id = #0ebd1920 } ped_m_legs = { randomized_desc_id } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Street_Warrior_03", "Street Warrior 3", 0, "ped_body = { desc_id = #79ba29b6 } ped_m_legs = { randomized_desc_id } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Tombstone", "Tombstone", 0, "ped_body = { desc_id = Tombstone } scale = (1.1,0.9,0.9) ped_board = { desc_id = Skateboard }" },
	{ "Ped_M_NYPD_01", "M NYPD 1", 0, "ped_body = { desc_id = #343bf7cb } Stocky_scale_info ped_board = { desc_id = Skateboard }" },
	{ "Ped_Construction_Jhammer", "Construction Jhammer", 0, "ped_m_head = { desc_id = Ped_Worker_Head01 } ped_m_torso = { desc_id = Ped_Worker_Torso } ped_m_legs = { desc_id = Ped_Worker_Legs } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Construction_Manhole", "Construction Manhole", 0, "ped_m_head = { desc_id = Ped_Worker_Head02 } ped_m_torso = { desc_id = Ped_Worker_Torso } ped_m_legs = { desc_id = Ped_Worker_Legs } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Skater_NY1", "Skater NY1", 0, "ped_body = { desc_id = Skater_NY1 } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Skater_NY2", "Skater NY2", 0, "ped_body = { desc_id = Skater_NY2 } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Peralta", "Peralta", 0, "ped_body = { desc_id = Ped_Peralta } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Chef", "Chef", 0, "ped_body = { desc_id = Ped_Chef } ped_board = { desc_id = Skateboard }" },
	{ "Ped_BusinessMan_01", "BusinessMan 1", 0, "ped_body = { desc_id = #c7f0e71f } ped_board = { desc_id = Skateboard }" },
	{ "Ped_BusinessMan_02", "BusinessMan 2", 0, "ped_body = { desc_id = #5ef9b6a5 } ped_board = { desc_id = Skateboard }" },
	{ "Ped_BusinessMan_03", "BusinessMan 3", 0, "ped_body = { desc_id = #29fe8633 } ped_board = { desc_id = Skateboard }" },
	{ "Ped_BlkKid_01", "BlkKid 1", 0, "ped_body = { desc_id = #91161540 } body_shape = kid1_scale_info ped_board = { desc_id = Skateboard }" },
	{ "Ped_BlkKid_02", "BlkKid 2", 0, "ped_body = { desc_id = #081f44fa } body_shape = kid1_scale_info ped_board = { desc_id = Skateboard }" },
	{ "Ped_BlkKid_03", "BlkKid 3", 0, "ped_body = { desc_id = #7f18746c } body_shape = kid3_scale_info ped_board = { desc_id = Skateboard }" },
	{ "Ped_Trooper", "Trooper", 0, "ped_body = { desc_id = Ped_Trooper } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Todd", "Todd", 0, "ped_body = { desc_id = Ped_Todd } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Clemens", "Clemens", 0, "ped_m_head = { desc_id = Ped_Clemens_head } ped_m_torso = { desc_id = Torso_Wht_Tshirt_03 } ped_m_legs = { randomized_desc_id } ped_board = { desc_id = Skateboard }" },
	{ "Ped_AfroJim", "AfroJim", 0, "ped_m_head = { desc_id = Ped_AfroJim_head } ped_m_torso = { desc_id = Torso_Wht_Tshirt_04 } ped_m_legs = { randomized_desc_id } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Doorman_01", "Doorman 1", 0, "ped_body = { desc_id = #488bbc83 } Stocky_scale_info ped_board = { desc_id = Skateboard }" },
	{ "Ped_Deskclerk_01", "Deskclerk 1", 0, "ped_body = { desc_id = #de1ed9db } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Leafblower", "Leafblower", 0, "ped_body = { desc_id = Ped_Leafblower } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Security_01", "Security 1", 0, "ped_m_head = { desc_id = Ped_Security_Head01 } ped_body = { desc_id = Ped_Security_Body } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Security_02", "Security 2", 0, "ped_m_head = { desc_id = Ped_Security_Head02 } ped_body = { desc_id = Ped_Security_Body } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Security_03", "Security 3", 0, "ped_m_head = { desc_id = Ped_Security_Head03 } ped_body = { desc_id = Ped_Security_Body } ped_board = { desc_id = Skateboard }" },
	{ "Ped_F_Security", "F Security", 1, "ped_body = { desc_id = Ped_F_Security } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Gardener_01", "Gardener 1", 0, "ped_m_head = { desc_id = Ped_Gardener_Head01 } ped_body = { desc_id = Ped_Gardener_Body } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Gardener_02", "Gardener 2", 0, "ped_m_head = { desc_id = Ped_Gardener_Head02 } ped_body = { desc_id = Ped_Gardener_Body } ped_board = { desc_id = Skateboard }" },
	{ "Ped_F_Gardener", "F Gardener", 1, "ped_body = { desc_id = Ped_F_Gardener } ped_board = { desc_id = Skateboard }" },
	{ "Ped_KGB_01", "KGB 1", 0, "ped_m_head = { desc_id = Ped_KGB_Head01 } ped_body = { desc_id = Ped_KGB_Body } ped_board = { desc_id = Skateboard }" },
	{ "Ped_KGB_02", "KGB 2", 0, "ped_m_head = { desc_id = Ped_KGB_Head02 } ped_body = { desc_id = Ped_KGB_Body } ped_board = { desc_id = Skateboard }" },
	{ "Ped_RGuard_01", "RGuard 1", 0, "ped_m_head = { desc_id = Ped_RGuard_Head01 } ped_body = { desc_id = Ped_RGuard_Body } ped_board = { desc_id = Skateboard }" },
	{ "Ped_RGuard_02", "RGuard 2", 0, "ped_m_head = { desc_id = Ped_RGuard_Head02 } ped_body = { desc_id = Ped_RGuard_Body } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Cameraman", "Cameraman", 0, "ped_body = { desc_id = Ped_Cameraman } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Official_SC_01", "Official SC 1", 0, "ped_m_head = { desc_id = Head_OfficialA } ped_body = { desc_id = #0a3260e4 } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Official_SC_02", "Official SC 2", 0, "ped_m_head = { desc_id = Head_OfficialB } ped_body = { desc_id = #0a3260e4 } ped_board = { desc_id = Skateboard }" },
	{ "Ped_QBert", "QBert", 0, "ped_body = { desc_id = Ped_QBert } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Video", "Video", 0, "ped_body = { desc_id = Ped_Video } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Photo", "Photo", 0, "ped_body = { desc_id = Ped_Photo } ped_board = { desc_id = Skateboard }" },
	{ "Ped_SCJ_Worker", "SCJ Worker", 0, "ped_m_head = { desc_id = Ped_Worker_Head01 } ped_m_torso = { desc_id = Ped_Worker_Torso } ped_m_legs = { desc_id = Ped_Worker_Legs } ped_board = { desc_id = Skateboard }" },
	{ "Ped_SCJ_Judge_01", "SCJ Judge 1", 0, "ped_m_head = { desc_id = Head_Wht_01 } ped_m_torso = { desc_id = Torso_Wht_Judge } ped_m_legs = { desc_id = Legs_Jeans_01 } ped_board = { desc_id = Skateboard }" },
	{ "Ped_SCJ_Judge_02", "SCJ Judge 2", 0, "ped_m_head = { desc_id = Head_Wht_02 } ped_m_torso = { desc_id = Torso_Wht_Judge } ped_m_legs = { desc_id = Legs_Jeans_01 } ped_board = { desc_id = Skateboard }" },
	{ "Ped_SCJ_Judge_03", "SCJ Judge 3", 0, "ped_m_head = { desc_id = Head_Wht_03 } ped_m_torso = { desc_id = Torso_Wht_Judge } ped_m_legs = { desc_id = Legs_Cargos_04 } ped_board = { desc_id = Skateboard }" },
	{ "Ped_SCJ_Judge_04", "SCJ Judge 4", 0, "ped_m_head = { desc_id = Head_JJagger } ped_m_torso = { desc_id = Torso_Wht_Judge } ped_m_legs = { desc_id = Legs_Jeans_01 } ped_board = { desc_id = Skateboard }" },
	{ "Ped_SCJ_Judge_05", "SCJ Judge 5", 0, "ped_m_head = { desc_id = KGutierez } ped_m_torso = { desc_id = Torso_Wht_Judge } ped_m_legs = { desc_id = Legs_Jeans_02 } ped_board = { desc_id = Skateboard }" },
	{ "Ped_SCJ_Judge_06", "SCJ Judge 6", 0, "ped_m_head = { desc_id = Head_CRausch } ped_m_torso = { desc_id = Torso_Wht_Judge } ped_m_legs = { desc_id = Legs_Cargos_01 } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Bartender", "Bartender", 0, "ped_m_head = { desc_id = Head_TBarber } ped_m_torso = { desc_id = Torso_wht_hawaii } ped_m_legs = { desc_id = Legs_Cargos_02 } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Film", "Film", 0, "ped_body = { desc_id = Ped_Film } ped_board = { desc_id = Skateboard }" },
	{ "Ped_Surfer", "Surfer", 0, "ped_body = { desc_id = Ped_Surfer } ped_board = { desc_id = Skateboard }" },
	{ "Ped_KISS_Paul", "KISS Paul", 0, "ped_body = { desc_id = Ped_KISS_Paul } ped_board = { desc_id = Skateboard }" },
	{ "Ped_KISS_Peter", "KISS Peter", 0, "ped_body = { desc_id = Ped_KISS_Peter } ped_board = { desc_id = Skateboard }" },
	{ "Ped_KISS_Ace", "KISS Ace", 0, "ped_body = { desc_id = Ped_KISS_Ace } ped_board = { desc_id = Skateboard }" },
	{ "Ped_KISS_Gene", "KISS Gene", 0, "ped_body = { desc_id = Ped_KISS_Gene } ped_board = { desc_id = Skateboard }" },
	{ "PedPro_Hawk", "Ped Hawk", 0, "ped_body = { desc_id = PedPro_Hawk } ped_board = { desc_id = Skateboard }" },
	{ "PedPro_Koston", "Ped Koston", 0, "ped_body = { desc_id = PedPro_Koston } ped_board = { desc_id = Skateboard }" },
	{ "PedPro_Burnquist", "Ped Burnquist", 0, "ped_body = { desc_id = PedPro_Burnquist } ped_board = { desc_id = Skateboard }" },
	{ "PedPro_Lasek", "Ped Lasek", 0, "ped_body = { desc_id = PedPro_Lasek } ped_board = { desc_id = Skateboard }" },
	{ "PedPro_Mullen", "Ped Mullen", 0, "ped_body = { desc_id = PedPro_Mullen } ped_board = { desc_id = Skateboard }" },
	{ "PedPro_Muska", "Ped Muska", 0, "ped_body = { desc_id = PedPro_Muska } ped_board = { desc_id = Skateboard }" },
	{ "PedPro_Margera", "Ped Margera", 0, "ped_body = { desc_id = PedPro_Margera } ped_board = { desc_id = Skateboard }" },
	{ "PedPro_Rodrigez", "Ped Rodrigez", 0, "ped_body = { desc_id = PedPro_Rodrigez } ped_board = { desc_id = Skateboard }" },
	{ "PedPro_Reynolds", "Ped Reynolds", 0, "ped_body = { desc_id = PedPro_Reynolds } ped_board = { desc_id = Skateboard }" },
	{ "PedPro_Vallely", "Ped Vallely", 0, "ped_body = { desc_id = PedPro_Vallely } ped_board = { desc_id = Skateboard }" },
};

// GTA San Andreas peds (desktop, Marcus's own models): converted from his
// XNALara .xps rips by desktop/tools/xps_to_thug.py into
// data/models/gta/<name>/. Each one, when its files are there, becomes a
// ped_body part (cas_ped_m.qb) and a pro skater after THUG's peds. GTA's
// women are converted at a man's height and shrunk by female_scale_info.
struct PersoGTA { const char *nom, *affiche; int femme; const char *dossier; float taille; };
static const PersoGTA s_gta[] = {
	{ "andre", "Andre", 0 },
	{ "male01", "MALE01", 0 },
	{ "bfost", "BFOST", 1 },
	{ "bmori", "BMORI", 0 },
	{ "bmost", "BMOST", 0 },
	{ "bmyap", "BMYAP", 0 },
	{ "bmybu", "BMYBU", 0 },
	{ "bmybe", "BMYBE", 0 },
	{ "bmydj", "BMYDJ", 0 },
	{ "bmyri", "BMYRI", 0 },
	{ "bmycr", "BMYCR", 0 },
	{ "bmyst", "BMYST", 0 },
	{ "wmybmx", "WMYBMX", 0 },
	{ "wbdyg1", "WBDYG1", 0 },
	{ "wbdyg2", "WBDYG2", 0 },
	{ "wmybp", "WMYBP", 0 },
	{ "wmycon", "WMYCON", 0 },
	{ "bmydrug", "BMYDRUG", 0 },
	{ "wmydrug", "WMYDRUG", 0 },
	{ "hmydrug", "HMYDRUG", 0 },
	{ "dwmolc1", "DWMOLC1", 0 },
	{ "dwmolc2", "DWMOLC2", 0 },
	{ "dwfolc", "DWFOLC", 1 },
	{ "dwmylc1", "DWMYLC1", 0 },
	{ "hmogar", "HMOGAR", 0 },
	{ "wmygol1", "WMYGOL1", 0 },
	{ "wmygol2", "WMYGOL2", 0 },
	{ "hfori", "HFORI", 1 },
	{ "hfost", "HFOST", 1 },
	{ "hmori", "HMORI", 0 },
	{ "hmybe", "HMYBE", 0 },
	{ "hmyri", "HMYRI", 0 },
	{ "hmyst", "HMYST", 0 },
	{ "omokung", "OMOKUNG", 0 },
	{ "wmymech", "WMYMECH", 0 },
	// GTA SA extras (Marcus's "GTA EXTRAS" rips): rigged .dae by
	// desktop/tools/gtadae_to_thug.py, plain .obj rigged off the closest .dae by
	// desktop/tools/gtaobj_to_thug.py; data/models/gta/<name>/.
	{ "ogloc", "OG Loc", 0 },
	{ "dnb3", "Da Nang Boy 3", 0 },
	// THPS2 skaters (Marcus's own DAE rips, desktop/tools/dae_to_thug.py),
	// data/models/thps2/<name>/.
	{ "andrewreynolds", "Andrew Reynolds", 0, "thps2" },
	{ "andrewreynolds_styleb", "Andrew Reynolds", 0, "thps2" },
	{ "bobburnquist", "Bob Burnquist", 0, "thps2" },
	{ "bobburnquist_styleb", "Bob Burnquist", 0, "thps2" },
	{ "buckylasek", "Bucky Lasek", 0, "thps2" },
	{ "buckylasek_styleb", "Bucky Lasek", 0, "thps2" },
	{ "chadmuska", "Chad Muska", 0, "thps2" },
	{ "chadmuska_styleb", "Chad Muska", 0, "thps2" },
	{ "erickoston", "Eric Koston", 0, "thps2" },
	{ "erickoston_styleb", "Eric Koston", 0, "thps2" },
	{ "jamiethomas", "Jamie Thomas", 0, "thps2" },
	{ "jamiethomas_styleb", "Jamie Thomas", 0, "thps2" },
	{ "kareemcampbell", "Kareem Campbell", 0, "thps2" },
	{ "kareemcampbell_styleb", "Kareem Campbell", 0, "thps2" },
	{ "rodneymullen", "Rodney Mullen", 0, "thps2" },
	{ "rodneymullen_styleb", "Rodney Mullen", 0, "thps2" },
	{ "runeglifberg", "Rune Glifberg", 0, "thps2" },
	{ "runeglifberg_styleb", "Rune Glifberg", 0, "thps2" },
	{ "stevecaballero", "Steve Caballero", 0, "thps2" },
	{ "stevecaballero_styleb", "Steve Caballero", 0, "thps2" },
	{ "hawk2", "Tony Hawk", 0, "thps2" },
	{ "hawk2b", "Tony Hawk", 0, "thps2" },
	{ "secret4", "Tony Hawk", 0, "thps2" },
	{ "officerdick", "Officer Dick", 0, "thps2" },
	{ "officerdick_styleb", "Officer Dick", 0, "thps2" },
	{ "privatecarrera", "Private Carrera", 1, "thps2" },
	{ "spiderman", "Spider-Man", 0, "thps2" },
	{ "spiderman_styleb", "Spider-Man", 0, "thps2" },
	{ "spiderman_stylec", "Spider-Man", 0, "thps2" },
	{ "spiderman_styled", "Spider-Man", 0, "thps2" },
	// Red Dead Revolver characters (Marcus's PS2 disc, SWAT.DAT,
	// desktop/tools/rdr_to_thug.py), data/models/rdr/<name>/. Unnamed ones keep
	// their game file code.
	{ "smileyfawler", "Smiley Fawler", 0, "rdr" },
	{ "dan", "Dan", 0, "rdr" },
	{ "buffalosoldier", "Buffalo Soldier", 0, "rdr" },
	{ "cooper", "Cooper", 0, "rdr" },
	{ "mrblack", "Mr. Black", 0, "rdr" },
	{ "rdr_brb", "BRB", 0, "rdr" },
	{ "rdr_brc", "BRC", 0, "rdr" },
	{ "rdr_bsd", "BSD", 0, "rdr" },
	{ "rdr_bt1", "BT1", 0, "rdr" },
	{ "rdr_bt2", "BT2", 0, "rdr" },
	{ "clydetheblade", "Clyde Slade", 0, "rdr" },
	{ "christina", "Christina", 1, "rdr" },
	{ "nateharlow", "Nate Harlow", 0, "rdr" },
	{ "generaldiego", "General Diego", 0, "rdr" },
	{ "rdr_dvy", "DVY", 0, "rdr" },
	{ "bloodytom", "Bloody Tom", 0, "rdr" },
	{ "charliehancock", "Charlie Hancock", 0, "rdr" },
	{ "rdr_gip", "GIP", 0, "rdr" },
	{ "rdr_gsg", "GSG", 0, "rdr" },
	{ "rdr_gsh", "GSH", 0, "rdr" },
	{ "rdr_gsw", "GSW", 0, "rdr" },
	{ "hedgehogthornton", "Hedgehog Thornton", 0, "rdr" },
	{ "jackswift", "Jack Swift", 0, "rdr" },
	{ "sheriffbartlett", "Sheriff Bartlett", 0, "rdr" },
	{ "rdr_kya", "KYA", 0, "rdr" },
	{ "fallingstar", "Falling Star", 1, "rdr" },
	{ "udokang", "Udo Kang", 0, "rdr" },
	{ "youngred", "Young Red", 0, "rdr" },
	{ "mrkelly", "Mr. Kelly", 0, "rdr" },
	{ "cornetbrother", "Cornet Brother", 0, "rdr" },
	{ "standingsnake", "Standing Snake", 0, "rdr" },
	{ "smitty", "Smitty", 0, "rdr" },
	{ "rdr_np1", "NP1", 0, "rdr" },
	{ "rdr_np2", "NP2", 0, "rdr" },
	{ "rdr_np4", "NP4", 0, "rdr" },
	{ "rdr_npa", "NPA", 1, "rdr" },
	{ "natlie", "Natlie", 1, "rdr" },
	{ "rdr_owb", "OWB", 0, "rdr" },
	{ "rdr_own02", "OWN02", 0, "rdr" },
	{ "rdr_own03", "OWN03", 0, "rdr" },
	{ "professorperry", "Professor Perry", 0, "rdr" },
	{ "redharlow", "Red Harlow", 0, "rdr" },
	{ "twiggy", "Twiggy", 0, "rdr" },
	// 2026-11-10 pack (Marcus's "THUG models for conversion"): GTA SA/VC story cast
	// (xps_to_thug.py), GTA III, The Warriors, Half-Life, Kingdom Hearts
	// (gtaobj_to_thug.py), the Simpsons (tpose_to_thug.py); data/models/gta/<name>/.
	// The last field shrinks the whole skater (body_shape scale): kids, cartoon heads.
	{ "cesar", "Cesar Vialpando", 0 },
	{ "claude", "Claude", 0 },
	{ "emmet", "Emmet", 0 },
	{ "maccer", "Maccer", 0 },
	{ "oglocburger", "Burger Loc", 0 },
	{ "sindacco", "Johnny Sindacco", 0 },
	{ "tbone", "T-Bone Mendez", 0 },
	{ "einstein", "Einstein", 0 },
	{ "luther", "Luther", 0 },
	{ "slick", "Slick", 0 },
	{ "walter", "Walter", 0 },
	// ReTHAWed (THAW PC mod) models, rethawed_skaters.py
	{ "rt_thps1_alien", "Alien", 0, "rethawed/thps1", 0.7f },
	{ "rt_thps1_carrera", "Private Carrera", 1, "rethawed/thps1" },
	{ "rt_thps1_joel", "Joel Jewett", 0, "rethawed/thps1" },
	{ "rt_thps1_officer", "Officer Dick", 0, "rethawed/thps1" },
	{ "rt_thps1_rasta", "Rasta", 0, "rethawed/thps1" },
	{ "rt_thps1_skater", "Skater", 0, "rethawed/thps1" },
	{ "rt_thps1_burnquist", "Bob Burnquist", 0, "rethawed/thps1" },
	{ "rt_thps1_campbell", "Kareem Campbell", 0, "rethawed/thps1" },
	{ "rt_thps1_glifberg", "Rune Glifberg", 0, "rethawed/thps1" },
	{ "rt_thps1_hawk_dlx", "Tony Hawk", 0, "rethawed/thps1" },
	{ "rt_thps1_hawk_psx", "Tony Hawk", 0, "rethawed/thps1" },
	{ "rt_thps1_lasek", "Bucky Lasek", 0, "rethawed/thps1" },
	{ "rt_thps1_muska", "Chad Muska", 0, "rethawed/thps1" },
	{ "rt_thps1_reynolds", "Andrew Reynolds", 0, "rethawed/thps1" },
	{ "rt_thps1_rowley", "Geoff Rowley", 0, "rethawed/thps1" },
	{ "rt_thps1_steamer", "Elissa Steamer", 1, "rethawed/thps1" },
	{ "rt_thps1_thomas", "Jamie Thomas", 0, "rethawed/thps1" },
	{ "rt_thps3_bam", "Bam Margera", 0, "rethawed/thps3" },
	{ "rt_thps3_bam_alt", "Bam Margera", 0, "rethawed/thps3" },
	{ "rt_thps3_bam_psx", "Bam Margera", 0, "rethawed/thps3" },
	{ "rt_thps3_cab", "Steve Caballero", 0, "rethawed/thps3" },
	{ "rt_thps3_cab_psx", "Steve Caballero", 0, "rethawed/thps3" },
	{ "rt_thps3_hawk", "Tony Hawk", 0, "rethawed/thps3" },
	{ "rt_thps3_hawk_psx", "Tony Hawk", 0, "rethawed/thps3" },
	{ "rt_thps3_hawk_beta", "Tony Hawk", 0, "rethawed/thps3" },
	{ "rt_thps3_kareem", "Kareem Campbell", 0, "rethawed/thps3" },
	{ "rt_thps3_campbell_psx", "Kareem Campbell", 0, "rethawed/thps3" },
	{ "rt_thps3_koston", "Eric Koston", 0, "rethawed/thps3" },
	{ "rt_thps3_koston_psx", "Eric Koston", 0, "rethawed/thps3" },
	{ "rt_thps3_lasek", "Bucky Lasek", 0, "rethawed/thps3" },
	{ "rt_thps3_lasek_psx", "Bucky Lasek", 0, "rethawed/thps3" },
	{ "rt_thps3_mullen", "Rodney Mullen", 0, "rethawed/thps3" },
	{ "rt_thps3_mullen_psx", "Rodney Mullen", 0, "rethawed/thps3" },
	{ "rt_thps3_muska", "Chad Muska", 0, "rethawed/thps3" },
	{ "rt_thps3_muska_psx", "Chad Muska", 0, "rethawed/thps3" },
	{ "rt_thps3_reynolds", "Andrew Reynolds", 0, "rethawed/thps3" },
	{ "rt_thps3_reynolds_psx", "Andrew Reynolds", 0, "rethawed/thps3" },
	{ "rt_thps3_rowley", "Geoff Rowley", 0, "rethawed/thps3" },
	{ "rt_thps3_rowley_beta", "Geoff Rowley", 0, "rethawed/thps3" },
	{ "rt_thps3_rowley_psx", "Geoff Rowley", 0, "rethawed/thps3" },
	{ "rt_thps3_rune", "Rune Glifberg", 0, "rethawed/thps3" },
	{ "rt_thps3_glifberg_psx", "Rune Glifberg", 0, "rethawed/thps3" },
	{ "rt_thps3_steamer", "Elissa Steamer", 1, "rethawed/thps3" },
	{ "rt_thps3_steamer_psx", "Elissa Steamer", 1, "rethawed/thps3" },
	{ "rt_thps3_thomas", "Jamie Thomas", 0, "rethawed/thps3" },
	{ "rt_thps3_thomas_psx", "Jamie Thomas", 0, "rethawed/thps3" },
	{ "rt_thps3_labum", "LA Bum", 0, "rethawed/thps3" },
	{ "rt_thps3_ped_a", "Pedestrian", 0, "rethawed/thps3" },
	{ "rt_thps3_ped_b", "Pedestrian", 0, "rethawed/thps3" },
	{ "rt_thps3_ped_c", "Pedestrian", 0, "rethawed/thps3" },
	{ "rt_thps3_carrera", "Private Carrera", 1, "rethawed/thps3" },
	{ "rt_thps3_carrera_psx", "Private Carrera", 1, "rethawed/thps3" },
	{ "rt_thps3_officer_dick", "Officer Dick", 0, "rethawed/thps3" },
	{ "rt_thps3_officer_dick_psx", "Officer Dick", 0, "rethawed/thps3" },
	{ "rt_thps3_pirate", "Pirate", 0, "rethawed/thps3" },
	{ "rt_thps3_rasta", "Rasta", 0, "rethawed/thps3" },
	{ "rt_thps3_slater", "Kelly Slater", 0, "rethawed/thps3" },
	{ "rt_thps3_thinman", "Thin Man", 0, "rethawed/thps3" },
	{ "rt_thps3_thinman_beta", "Thin Man", 0, "rethawed/thps3" },
	{ "rt_thps3_wolverine", "Wolverine", 0, "rethawed/thps3" },
	{ "rt_thps3_wolverine_psx", "Wolverine", 0, "rethawed/thps3" },
	{ "rt_thps3_demoness", "Demoness", 1, "rethawed/thps3" },
	{ "rt_thps3_demoness_inferno", "Demoness", 1, "rethawed/thps3" },
	{ "rt_thps3_doomguy", "Doom Guy", 0, "rethawed/thps3" },
	{ "rt_thps3_eyeball_bride", "Eyeball Bride", 1, "rethawed/thps3" },
	{ "rt_thps3_maul", "Darth Maul", 0, "rethawed/thps3" },
	{ "rt_thps3_neversoft_guy", "Neversoft Guy", 0, "rethawed/thps3" },
	{ "rt_thps3_ollie", "Ollie", 0, "rethawed/thps3" },
	{ "rt_thps3_skater_x", "Skater", 0, "rethawed/thps3" },
	{ "rt_thps4_burnquist", "Bob Burnquist", 0, "rethawed/thps4" },
	{ "rt_thps4_caballero", "Steve Caballero", 0, "rethawed/thps4" },
	{ "rt_thps4_campbell", "Kareem Campbell", 0, "rethawed/thps4" },
	{ "rt_thps4_glifberg", "Rune Glifberg", 0, "rethawed/thps4" },
	{ "rt_thps4_hawk", "Tony Hawk", 0, "rethawed/thps4" },
	{ "rt_thps4_hawk_beta", "Tony Hawk", 0, "rethawed/thps4" },
	{ "rt_thps4_koston", "Eric Koston", 0, "rethawed/thps4" },
	{ "rt_thps4_lasek", "Bucky Lasek", 0, "rethawed/thps4" },
	{ "rt_thps4_margera", "Bam Margera", 0, "rethawed/thps4" },
	{ "rt_thps4_mullen", "Rodney Mullen", 0, "rethawed/thps4" },
	{ "rt_thps4_muska", "Chad Muska", 0, "rethawed/thps4" },
	{ "rt_thps4_reynolds", "Andrew Reynolds", 0, "rethawed/thps4" },
	{ "rt_thps4_rowley", "Geoff Rowley", 0, "rethawed/thps4" },
	{ "rt_thps4_steamer", "Elissa Steamer", 1, "rethawed/thps4" },
	{ "rt_thps4_thomas", "Jamie Thomas", 0, "rethawed/thps4" },
	{ "rt_thps4_vallely", "Mike Vallely", 0, "rethawed/thps4" },
	{ "rt_thps4_chef", "Chef", 0, "rethawed/thps4" },
	{ "rt_thps4_clown_a", "Clown", 0, "rethawed/thps4", 0.7f },
	{ "rt_thps4_clown_a_hd", "Clown", 0, "rethawed/thps4" },
	{ "rt_thps4_clown_b", "Clown", 0, "rethawed/thps4", 0.7f },
	{ "rt_thps4_daisy", "Daisy", 1, "rethawed/thps4" },
	{ "rt_thps4_eddie", "Eddie", 0, "rethawed/thps4" },
	{ "rt_thps4_jango", "Jango Fett", 0, "rethawed/thps4" },
	{ "rt_thps4_kenny", "Kenny", 0, "rethawed/thps4" },
	{ "rt_trey_kincaid", "Trey Kincaid", 0, "rethawed/other" },
	{ "rt_jjj", "J. Jonah Jameson", 0, "rethawed/other" },
	// ReTHAWed skater mods (2026-11-14), rethawed_mods.py
	{ "rt_andy_macdonald", "Andy MacDonald", 0, "rethawed/mods" },
	{ "rt_big_smoke", "Big Smoke", 0, "rethawed/mods" },
	{ "rt_carl_johnson", "Carl Johnson", 0, "rethawed/mods" },
	{ "rt_crash", "Crash", 0, "rethawed/mods", 0.75f },
	{ "rt_dagoth_ur", "Dagoth Ur", 0, "rethawed/mods" },
	{ "rt_goofy", "Goofy", 0, "rethawed/mods" },
	{ "rt_max", "Max", 0, "rethawed/mods" },
	{ "rt_gordon_freeman", "Gordon Freeman", 0, "rethawed/mods" },
	{ "rt_gordon_freeman_2", "Gordon Freeman", 0, "rethawed/mods" },
	{ "rt_gordon_freeman_3", "Gordon Freeman", 0, "rethawed/mods" },
	{ "rt_gordon_freeman_4", "Gordon Freeman", 0, "rethawed/mods" },
	{ "rt_cara_beth_burnside", "Cara-Beth Burnside", 1, "rethawed/mods" },
	{ "rt_daewon_song", "Daewon Song", 0, "rethawed/mods" },
	{ "rt_dave_carnie", "Dave Carnie", 0, "rethawed/mods" },
	{ "rt_demon", "Demon", 0, "rethawed/mods" },
	{ "rt_ed_templeton", "Ed Templeton", 0, "rethawed/mods" },
	{ "rt_golgotha", "Golgotha", 0, "rethawed/mods" },
	{ "rt_hang_man", "Hang Man", 0, "rethawed/mods" },
	{ "rt_john_cardiel", "John Cardiel", 0, "rethawed/mods" },
	{ "rt_master_ao", "Master Ao", 0, "rethawed/mods" },
	{ "rt_pigpen", "Pigpen", 0, "rethawed/mods" },
	{ "rt_rex", "Rex", 0, "rethawed/mods" },
	{ "rt_skator", "Skator", 0, "rethawed/mods" },
	{ "rt_stanley", "Stanley", 0, "rethawed/mods" },
	{ "rt_willy_santos", "Willy Santos", 0, "rethawed/mods" },
	{ "rt_j_c_denton", "J.C. Denton", 0, "rethawed/mods" },
	{ "rt_jill_valentine", "Jill Valentine", 1, "rethawed/mods" },
	{ "rt_cory_nastazio", "Cory Nastazio", 0, "rethawed/mods" },
	{ "rt_dennis_mccoy", "Dennis McCoy", 0, "rethawed/mods" },
	{ "rt_granny", "Granny", 1, "rethawed/mods" },
	{ "rt_joe_kowalski", "Joe Kowalski", 0, "rethawed/mods" },
	{ "rt_kevin_robinson", "Kevin Robinson", 0, "rethawed/mods" },
	{ "rt_mat_hoffman", "Mat Hoffman", 0, "rethawed/mods" },
	{ "rt_mike_escamilla", "Mike Escamilla", 0, "rethawed/mods" },
	{ "rt_rick_thorne", "Rick Thorne", 0, "rethawed/mods" },
	{ "rt_simon_tabron", "Simon Tabron", 0, "rethawed/mods" },
	{ "rt_tony_hawk", "Tony Hawk", 0, "rethawed/mods" },
	{ "rt_max_payne", "Max Payne", 0, "rethawed/mods" },
	{ "rt_pipo_monkey", "Pipo Monkey", 0, "rethawed/mods", 0.5f },
	{ "rt_pipo_monkey_2", "Pipo Monkey", 0, "rethawed/mods", 0.5f },
	{ "rt_pipo_monkey_3", "Pipo Monkey", 0, "rethawed/mods", 0.5f },
	{ "rt_pipo_monkey_4", "Pipo Monkey", 0, "rethawed/mods", 0.5f },
	{ "rt_pipo_monkey_5", "Pipo Monkey", 0, "rethawed/mods", 0.5f },
	{ "rt_pipo_monkey_6", "Pipo Monkey", 0, "rethawed/mods", 0.5f },
	{ "rt_pipo_monkey_7", "Pipo Monkey", 0, "rethawed/mods", 0.5f },
	{ "rt_rat_fink", "Rat Fink", 0, "rethawed/mods" },
	{ "rt_rat_fink_2", "Rat Fink", 0, "rethawed/mods" },
	{ "rt_ryder", "Ryder", 0, "rethawed/mods" },
	{ "rt_sweet", "Sweet", 0, "rethawed/mods" },
	{ "rt_cleon", "Cleon", 0, "rethawed/mods" },
	{ "rt_ajax", "Ajax", 0, "rethawed/mods" },
	{ "rt_cochise", "Cochise", 0, "rethawed/mods" },
	{ "rt_cowboy", "Cowboy", 0, "rethawed/mods" },
	{ "rt_fox", "Fox", 0, "rethawed/mods" },
	{ "rt_rembrandt", "Rembrandt", 0, "rethawed/mods" },
	{ "rt_snow", "Snow", 0, "rethawed/mods" },
	{ "rt_swan", "Swan", 0, "rethawed/mods" },
	{ "rt_vermin", "Vermin", 0, "rethawed/mods" },
	{ "rt_tiny_hawk", "Tiny Hawk", 0, "rethawed/mods", 0.6f },
	{ "rt_tommy_vercetti", "Tommy Vercetti", 0, "rethawed/mods" },
	{ "rt_too_much_coffee_man", "Too Much Coffee Man", 0, "rethawed/mods" },
	// Garry's Mod player model packs (2026-11-14), gmod_skaters.py
	{ "gm_dx_alexjacobson", "Alex Jacobson", 0, "gmod" },
	{ "gm_dx_bartender", "Bartender", 0, "gmod" },
	{ "gm_dx_butler", "Butler", 0, "gmod" },
	{ "gm_dx_jock", "Jock", 0, "gmod" },
	{ "gm_dx_joegreene", "Joe Greene", 0, "gmod" },
	{ "gm_dx_maid", "Maid", 1, "gmod" },
	{ "gm_dx_mechanic", "Mechanic", 0, "gmod" },
	{ "gm_dx_mib", "MIB", 0, "gmod" },
	{ "gm_dx_pauldenton", "Paul Denton", 0, "gmod" },
	{ "gm_dx_scubadiver", "Scuba Diver", 0, "gmod" },
	{ "gm_dx_secretservice", "Secret Service", 0, "gmod" },
	{ "gm_dx_tobyatanwe", "Toby Atanwe", 0, "gmod" },
	{ "gm_dx_wib", "WIB", 1, "gmod" },
	{ "gm_mh_cash", "James Earl Cash", 0, "gmod" },
	{ "gm_mh_cerberus", "Cerberus", 0, "gmod" },
	{ "gm_mh_cerberusleader", "Cerberus Leader", 0, "gmod" },
	{ "gm_mh_journalist", "Journalist", 1, "gmod" },
	{ "gm_mh_monkey", "Monkey", 0, "gmod" },
	{ "gm_mh_rabbit", "White Rabbit", 0, "gmod" },
	{ "gm_mh_tramp", "Tramp", 0, "gmod" },
	{ "gm_mp_aesirsecurity", "Aesir Security", 0, "gmod" },
	{ "gm_mp_candydawn", "Candy Dawn", 1, "gmod" },
	{ "gm_mp_finitobrother1", "Joey Finito", 0, "gmod" },
	{ "gm_mp_finitobrother2", "Virgilio Finito", 0, "gmod" },
	{ "gm_mp_frankiethebat", "Frankie Niagara", 0, "gmod" },
	{ "gm_mp_joesalem", "Joe Salem", 0, "gmod" },
	{ "gm_mp_junkie", "Junkie", 0, "gmod" },
	{ "gm_mp_killersuit", "Killer Suit", 0, "gmod" },
	{ "gm_mp_killertrenchcoat", "Killer Trenchcoat", 0, "gmod" },
	{ "gm_mp_labjunkie", "Lab Junkie", 0, "gmod" },
	{ "gm_mp_lisapunchinello", "Lisa Punchinello", 1, "gmod" },
	{ "gm_mp_mercenary", "Mercenary", 0, "gmod" },
	{ "gm_mp_michellepayne", "Michelle Payne", 1, "gmod" },
	{ "gm_mp_mobstercoat", "Mobster", 0, "gmod" },
	{ "gm_mp_mobsterhood", "Mobster", 0, "gmod" },
	{ "gm_mp_mobsterjacket", "Mobster", 0, "gmod" },
	{ "gm_mp_mobstermademan", "Mobster", 0, "gmod" },
	{ "gm_mp_mobstermademanfat", "Mobster", 0, "gmod" },
	{ "gm_mp_mobsterrussian", "Mobster", 0, "gmod" },
	{ "gm_mp_mobsterslim", "Mobster", 0, "gmod" },
	{ "gm_mp_mobstersuit", "Mobster", 0, "gmod" },
	{ "gm_mp_mobstersuitfat", "Mobster", 0, "gmod" },
	{ "gm_mp_nicolehorne", "Nicole Horne", 1, "gmod" },
	{ "gm_mp_pilateprovidence", "Pilate Providence", 0, "gmod" },
	{ "gm_mp_transitcop", "Transit Cop", 0, "gmod" },
	{ "gm_mp_vincemugnaio", "Vince Mugnaio", 0, "gmod" },
	{ "gm_mp_vinniegognitti", "Vinnie Gognitti", 0, "gmod" },
	{ "gm_qe_ranger", "Ranger", 0, "gmod" },
};
static const char *gta_dossier( const PersoGTA &g ) { return g.dossier ? g.dossier : "gta"; }
enum { NB_GTA = sizeof( s_gta ) / sizeof( s_gta[0] ) };

static bool gta_installe( const PersoGTA &g )
{
	char vita[256], chemin[1024];
	snprintf( vita, sizeof( vita ), "ux0:data/thug/Data/models/%s/%s/%s.skin.xbx", gta_dossier( g ), g.nom, g.nom );
	desktop_host_path( vita, chemin, sizeof( chemin ));
	FILE *f = fopen( chemin, "rb" );
	if( f ) fclose( f );
	return f != NULL;
}

// The installed ones, looked up once.
static const std::vector<int> &gta_presents( void )
{
	static std::vector<int> v;
	static bool vu = false;
	if( !vu )
	{
		vu = true;
		for( int i = 0; i < NB_GTA; ++i ) if( gta_installe( s_gta[i] )) v.push_back( i );
		VLOG( "MUS", "GTA skaters: %d of %d installed", (int)v.size(), (int)NB_GTA );
	}
	return v;
}

// ped_body = [ ... ] (cas_ped_m.qb): the GTA bodies go first.
static void patch_gta_corps( const unsigned char *qb, const std::vector<Jeton> &j, std::vector<Modif> &m )
{
	const uint32_t n = crc( "ped_body" );
	for( size_t k = 0; k + 2 < j.size(); ++k )
	{
		if( !est_nom( qb, j[k], n ) || qb[j[k + 1].pos] != T_EGAL ) continue;
		size_t a = sans_eol( qb, j, k + 2 );
		if( a >= j.size() || qb[j[a].pos] != T_TAB ) continue;
		const std::vector<int> &g = gta_presents();
		if( g.empty()) return;
		Ecrit w;
		for( size_t i = 0; i < g.size(); ++i )
		{
			char t[256];
			snprintf( t, sizeof( t ), "{ desc_id = desktop_gta_%s mesh = \"models/%s/%s/%s.skin\" no_random }\n",
			          s_gta[g[i]].nom, gta_dossier( s_gta[g[i]] ), s_gta[g[i]].nom, s_gta[g[i]].nom );
			compile_q( w, t );
		}
		m.push_back( Modif{ j[a].pos + j[a].taille, 0, w.o } );
		VLOG( "MUS", "ped_body: %d GTA bodies added", (int)g.size());
		return;
	}
}

// Pro-style profile for each extra skater (gen_skater_meta.py from
// skater_roster.py): own name, stats, trick list, specials, deck and voice.
struct MetaSkater
{
	const char *nom, *affiche, *prenom;
	int age;
	const char *ville, *stance, *pousse, *style;
	int stats[10];
	const char *tricks, *specials, *planche;
	int voix;		// bail vocal pitch in percent, 0 = silent like the real pros
};
#include "skater_meta.inc"

static const MetaSkater *meta_de( const char *nom )
{
	for( const MetaSkater &m : s_meta )
		if( !strcmp( m.nom, nom )) return &m;
	return NULL;
}

// Profile name checksum (desktop_ped_N) -> bail vocal pitch.
static std::vector<std::pair<uint32_t, int>> s_voix;

// Bail voice clips (data/voices/<skater>.txt from voice_banks.py): "pitch N"
// then one clip per line, relative to data/voices.
struct BanqueVoix { uint32_t nom; int pitch; std::vector<std::string> clips; int dernier; };
static std::vector<BanqueVoix> s_banques;

static void charge_banque( uint32_t nom, const char *cle )
{
	char vita[256], chemin[1024];
	snprintf( vita, sizeof( vita ), "ux0:data/thug/Data/voices/%s.txt", cle );
	desktop_host_path( vita, chemin, sizeof( chemin ));
	FILE *f = fopen( chemin, "rb" );
	if( !f )
	{
		static int n_log;
		if( n_log++ < 3 ) VLOG( "PCM", "bail voices: no %s", chemin );
		return;
	}
	BanqueVoix b = { nom, 100, {}, -1 };
	char l[512];
	while( fgets( l, sizeof( l ), f ))
	{
		size_t n = strlen( l );
		while( n && ( l[n - 1] == '\n' || l[n - 1] == '\r' || l[n - 1] == ' ' )) l[--n] = 0;
		if( !n || l[0] == '#' ) continue;
		if( !strncmp( l, "pitch ", 6 )) { b.pitch = atoi( l + 6 ); continue; }
		if( strchr( l, '"' ) || strstr( l, ".." )) continue;
		b.clips.push_back( std::string( "ux0:data/thug/Data/voices/" ) + l );
	}
	fclose( f );
	if( !b.clips.empty()) s_banques.push_back( b );
}

static BanqueVoix *banque_de( unsigned int nom )
{
	for( BanqueVoix &b : s_banques )
		if( b.nom == nom ) return &b;
	return NULL;
}

extern "C" int custom_skater_voice_pitch( unsigned int nom )
{
	if( const BanqueVoix *b = banque_de( nom )) return b->pitch > 0 ? b->pitch : 100;
	for( const auto &v : s_voix )
		if( v.first == nom ) return v.second;
	return 0;
}

extern "C" int custom_skater_voice_clip( unsigned int nom, char *out, int taille )
{
	BanqueVoix *b = banque_de( nom );
	if( !b || !out || taille <= 0 ) return 0;
	const int n = (int)b->clips.size();
	int k = rand() % n;
	if( n > 1 && k == b->dernier ) k = ( k + 1 + rand() % ( n - 1 )) % n;	// never the same twice running
	b->dernier = k;
	snprintf( out, taille, "%s", b->clips[k].c_str());
	return 1;
}

static std::string profil_pieton( int i, const PietonJouable &p, const MetaSkater *m )
{
	static const char *noms[10] = { "air", "run", "ollie", "speed", "spin", "switch",
		"flip_speed", "rail_balance", "lip_balance", "manual_balance" };
	static const MetaSkater defaut = { "", "", "Ped", -1, "", "regular", "mongo_when_switch", "street",
		{ 6, 6, 6, 6, 6, 6, 6, 6, 6, 6 }, "WolverineTricks",
		"{ trickslot = SpAir_L_D_Circle trickname = Trick_1234 } { trickslot = SpAir_R_U_Circle trickname = Trick_The900 } "
		"{ trickslot = SpGrind_U_D_Triangle trickname = Trick_FlipKickDad } { trickslot = SpMan_L_R_Triangle trickname = Trick_OneFootOneWheel }",
		"", 0 };
	const MetaSkater &d = m ? *m : defaut;
	std::string stats;
	for( int k = 0; k < 10; ++k )
	{
		char t[40];
		snprintf( t, sizeof( t ), "%s = %d ", noms[k], d.stats[k] );
		stats += t;
	}
	char tricks[64];
	if( d.tricks[0] == '{' ) snprintf( tricks, sizeof( tricks ), "desktop_tricks_%s", p.nom );
	else snprintf( tricks, sizeof( tricks ), "%s", d.tricks );
	char t[4096];
	snprintf( t, sizeof( t ),
		"{ display_name = \"%s\" first_name = \"%s\" file_name = \"Unimplemented\" skater_index = %d\n"
		"default_appearance = desktop_pedlook_%s name = desktop_ped_%s stance = %s pushstyle = %s trickstyle = %s\n"
		"is_pro = 1 is_head_locked = 1 is_locked = 1 is_male = %d age = %d hometown = \"%s\" points_available = 0 desktop_headshot = \"ped\"\n"
		"%s\n"
		"sponsors = [ ] trick_mapping = { } default_trick_mapping = %s no_edit no_edit_groups = [ secret_options ]\n"
		"max_specials = 11 specials = { [\n"
		"%s\n"
		"{ trickslot = Unassigned trickname = Unassigned } { trickslot = Unassigned trickname = Unassigned }\n"
		"{ trickslot = Unassigned trickname = Unassigned } { trickslot = Unassigned trickname = Unassigned }\n"
		"{ trickslot = Unassigned trickname = Unassigned } { trickslot = Unassigned trickname = Unassigned }\n"
		"{ trickslot = Unassigned trickname = Unassigned } { trickslot = Unassigned trickname = Unassigned }\n"
		"] } }\n",
		m ? d.affiche : p.affiche, d.prenom, 100 + i, p.nom, p.nom, d.stance, d.pousse, d.style,
		p.femme ? 0 : 1, d.age, d.ville, stats.c_str(), tricks, d.specials );
	return t;
}

// A real board (deck graphic + griptape) in place of the ped prop board.
static std::string avec_planche( std::string a, const MetaSkater *m )
{
	if( !m || !m->planche[0] ) return a;
	static const char *prop = "ped_board = { desc_id = Skateboard }";
	const size_t k = a.find( prop );
	if( k != std::string::npos ) a.replace( k, strlen( prop ), m->planche );
	else a += std::string( " " ) + m->planche;
	return a;
}

static void patch_pietons( const unsigned char *qb, const std::vector<Jeton> &j, std::vector<Modif> &m )
{
	const uint32_t n = crc( "master_skater_list" );
	for( size_t k = 0; k + 2 < j.size(); ++k )
	{
		if( !est_nom( qb, j[k], n ) || qb[j[k + 1].pos] != T_EGAL ) continue;
		size_t a = sans_eol( qb, j, k + 2 );
		if( a >= j.size() || qb[j[a].pos] != T_TAB ) continue;
		int niveau = 0;
		for( ; a < j.size(); ++a )
		{
			const unsigned char c = qb[j[a].pos];
			if( c == T_TAB || c == T_STRUCT ) ++niveau;
			else if(( c == T_FTAB || c == T_FSTRUCT ) && --niveau == 0 ) break;
		}
		if( a >= j.size() || qb[j[a].pos] != T_FTAB ) return;
		const int nb = (int)( sizeof( s_pietons ) / sizeof( s_pietons[0] ));
		// GTA peds after THUG's, numbered on from them.
		const std::vector<int> &g = gta_presents();
		std::vector<std::string> looks;
		std::vector<PietonJouable> tous( s_pietons, s_pietons + nb );
		for( int i = 0; i < nb; ++i ) looks.push_back( s_pietons[i].apparence );
		for( size_t i = 0; i < g.size(); ++i )
		{
			const PersoGTA &p = s_gta[g[i]];
			PietonJouable pj = { p.nom, p.affiche, p.femme, "" };
			tous.push_back( pj );
			char t[256];
			char forme[160] = "";
			if( p.taille > 0 && p.taille < 0.999f )	// shrunk skaters (Pipo Monkeys, kids): board kept full size (Marcus)
				snprintf( forme, sizeof( forme ), " body_shape = { scale = %.2f Bone_Board_Root = (%.2f,%.2f,%.2f) nonlocal_board }",
				          p.taille, 1.0f / p.taille, 1.0f / p.taille, 1.0f / p.taille );
			else if( p.taille > 0 ) snprintf( forme, sizeof( forme ), " body_shape = { scale = %.2f }", p.taille );
			else if( p.femme ) strcpy( forme, " body_shape = female_scale_info" );
			snprintf( t, sizeof( t ), "ped_body = { desc_id = desktop_gta_%s } ped_board = { desc_id = Skateboard }%s",
			          p.nom, forme );
			looks.push_back( t );
		}
		// Alphabetical by the name shown (Marcus), after THUG's own skaters
		{
			std::vector<size_t> o( tous.size());
			for( size_t i = 0; i < o.size(); ++i ) o[i] = i;
			auto nom_vu = [&]( size_t i ) {
				const MetaSkater *me = meta_de( tous[i].nom );
				return me ? me->affiche : tous[i].affiche;
			};
			std::stable_sort( o.begin(), o.end(), [&]( size_t x, size_t y ) {
				return strcasecmp( nom_vu( x ), nom_vu( y )) < 0;
			} );
			std::vector<PietonJouable> t2; std::vector<std::string> l2;
			for( size_t i : o ) { t2.push_back( tous[i] ); l2.push_back( looks[i] ); }
			tous.swap( t2 ); looks.swap( l2 );
		}
		Ecrit w1;
		Ecrit w2; w2.eol();
		s_voix.clear();
		s_banques.clear();
		int sans = 0;
		for( size_t i = 0; i < tous.size(); ++i )
		{
			const MetaSkater *me = meta_de( tous[i].nom );
			if( !me ) ++sans;
			compile_q( w1, profil_pieton( (int)i, tous[i], me ).c_str());
			// Not named like the profile: the select screen uses the profile name as a
			// screen element id, and a global struct of that name would replace it.
			std::string t = std::string( "desktop_pedlook_" ) + tous[i].nom + " = { " + avec_planche( looks[i], me ) + " }\n";
			if( me && me->tricks[0] == '{' )
				t += std::string( "desktop_tricks_" ) + tous[i].nom + " = " + me->tricks + "\n";
			compile_q( w2, t.c_str());
			const uint32_t nom_crc = crc(( std::string( "desktop_ped_" ) + tous[i].nom ).c_str());
			if( me && me->voix > 0 )
				s_voix.push_back( std::make_pair( nom_crc, me->voix ));
			charge_banque( nom_crc, tous[i].nom );
		}
		if( sans ) VLOG( "MUS", "skaters: %d without a profile in skater_meta.inc", sans );
		VLOG( "PCM", "bail voices: %d skaters with clips in data/voices", (int)s_banques.size());
		m.push_back( Modif{ j[a].pos, 0, w1.o } );
		m.push_back( Modif{ j.back().pos, 0, w2.o } );
		VLOG( "MUS", "skaters: %d peds + %d GTA added", nb, (int)g.size());
		return;
	}
}

// Bail vocals (animevents.qb): THUG only gives them to the create-a-skater
// ("ProfileEquals is_custom"). desktop_voiced also takes the extra skaters
// that have a voice (skater.cpp, pitched per skater in ScriptPlayStream).
static void patch_voix( const unsigned char *qb, const std::vector<Jeton> &j, std::vector<Modif> &m )
{
	static const char *scripts[] = { "HandleBailKneeStream", "HandleBailAnkleStream", "HandleBailKickStream" };
	const uint32_t c = crc( "is_custom" );
	for( const char *nom : scripts )
	{
		const uint32_t n = crc( nom );
		for( size_t k = 0; k + 1 < j.size(); ++k )
			if( qb[j[k].pos] == T_SCRIPT && est_nom( qb, j[k + 1], n ))
			{
				for( size_t b = k + 2; b < j.size() && qb[j[b].pos] != T_ENDSCRIPT; ++b )
					if( est_nom( qb, j[b], c ))
					{
						Ecrit w; w.nom( "desktop_voiced" );
						m.push_back( Modif{ j[b].pos, j[b].taille, w.o } );
						VLOG( "MUS", "%s: bail vocals for the extra skaters", nom );
					}
				break;
			}
	}
}

// Text naming the Xbox reads as the PS2 version's (Marcus): saves go to a
// "memory card (8MB) (for PlayStation 2)", the console is a PlayStation 2.
static const char *s_xbox_ps2[][2] = {
	{ "Please do not turn off your Xbox console.", "Do not remove the memory card (8MB) (for PlayStation 2) or switch off the console." },
	{ "Your Xbox does not have enough free blocks", "Your memory card (8MB) (for PlayStation 2) does not have enough free space" },
	{ "the hard disk", "the memory card (8MB) (for PlayStation 2)" },
	{ "hard disk", "memory card (8MB) (for PlayStation 2)" },
	{ "Hard Disk", "Memory Card (8MB) (for PlayStation 2)" },
	{ "HARD DISK", "MEMORY CARD (8MB) (FOR PLAYSTATION 2)" },
	{ "Xbox", "PlayStation 2" },
	{ "XBox", "PlayStation 2" },
	{ "XBOX", "PLAYSTATION 2" },
	// Save sizes: the desktop already counts 1 KB blocks, so only the unit changes
	{ "Free: 50000+", "Free: 50000+ KB" },
	{ " blocks", " KB" },
	{ "Free More Blocks", "Free More Space" },
};

static void patch_xbox( const unsigned char *qb, const std::vector<Jeton> &j, std::vector<Modif> &m )
{
	for( size_t k = 0; k < j.size(); ++k )
	{
		const unsigned char t = qb[j[k].pos];
		if( t != T_CHAINE && t != T_CHAINE_LOC ) continue;
		const uint32_t n = lit32( qb + j[k].pos + 1 );
		if( !n ) continue;
		std::string texte( (const char *)qb + j[k].pos + 5, n - 1 );
		bool change = false;
		for( size_t r = 0; r < sizeof( s_xbox_ps2 ) / sizeof( s_xbox_ps2[0] ); ++r )
			for( size_t i = 0; ( i = texte.find( s_xbox_ps2[r][0], i )) != std::string::npos; change = true )
			{
				texte.replace( i, strlen( s_xbox_ps2[r][0] ), s_xbox_ps2[r][1] );
				i += strlen( s_xbox_ps2[r][1] );
			}
		if( !change ) continue;
		Ecrit w; w.chaine( texte );
		w.o[0] = t;
		m.push_back( Modif{ j[k].pos, j[k].taille, w.o } );
	}
}

// Every secret skater in the select screen's head strip (it shows the ones
// whose unlock flag is set). Pedestrian stays locked: its ped list isn't in
// the game's files.
static const char *s_debut_secrets =
	"SetGlobalFlag flag = SKATER_UNLOCKED_IRONMAN\n"
	"SetGlobalFlag flag = SKATER_UNLOCKED_KISSDUDE\n"
	"SetGlobalFlag flag = SKATER_UNLOCKED_CREATURE\n"
	// Extra skaters' select-screen picture is SS_ped (headshot is "SS_" + first
	// name, and their real first names have no picture, so the sprite was lost).
	"if GotParam desktop_headshot\n"
	"<first_name> = <desktop_headshot>\n"
	"endif\n";

// Difficulty menu (create_career_difficulty_menu): Twisted and Demented
// after Sick, new stories only, before the description box is built.
static const char *s_difficultes =
	"if NOT GotParam from_ss_menu\n"
	"if GameModeEquals is_career\n"
	"make_main_menu_item { text = \"Twisted\" pad_choose_script = career_options_menu_exit pad_choose_params = { new_menu_script = set_career_difficulty dif = 2 desktop_twisted } }\n"
	"SetScreenElementProps { id = { current_menu child = 5 } event_handlers = [ { focus difficulty_menu_item_focus params = { description = \"Sick goals with every stat locked at 0 for the whole story\" } } { unfocus difficulty_menu_item_unfocus } ] replace_handlers }\n"
	"make_main_menu_item { text = \"Demented\" pad_choose_script = career_options_menu_exit pad_choose_params = { new_menu_script = desktop_demented_menu } }\n"
	"SetScreenElementProps { id = { current_menu child = 6 } event_handlers = [ { focus difficulty_menu_item_focus params = { description = \"Random skater, no saves. One run to beat it\" } } { unfocus difficulty_menu_item_unfocus } ] replace_handlers }\n"
	"endif\n"
	"endif\n";

static void patch_difficultes( const unsigned char *qb, const std::vector<Jeton> &j, std::vector<Modif> &m )
{
	const uint32_t n = crc( "create_career_difficulty_menu" ), barre = crc( "bar_color" );
	for( size_t k = 0; k + 1 < j.size(); ++k )
	{
		if( qb[j[k].pos] != T_SCRIPT || !est_nom( qb, j[k + 1], n )) continue;
		size_t b = k + 2;
		for( ; b < j.size() && qb[j[b].pos] != T_ENDSCRIPT; ++b )
			if( est_nom( qb, j[b], barre )) break;
		if( b >= j.size() || qb[j[b].pos] == T_ENDSCRIPT ) { VLOG( "MUS", "difficulty menu: bar_color not found" ); return; }
		while( b > k && qb[j[b].pos] != T_EOL && qb[j[b].pos] != T_EOLNUM ) --b;
		Ecrit w; compile_q( w, s_difficultes );
		m.push_back( Modif{ j[b].pos + j[b].taille, 0, w.o } );
		VLOG( "MUS", "difficulty menu: Twisted and Demented added" );
		return;
	}
}

// Puts text at the start of script 'nom', after its header line.
static void patch_debut( const unsigned char *qb, const std::vector<Jeton> &j, std::vector<Modif> &m,
                         const char *nom, const char *texte )
{
	const uint32_t n = crc( nom );
	for( size_t k = 0; k + 1 < j.size(); ++k )
		if( qb[j[k].pos] == T_SCRIPT && est_nom( qb, j[k + 1], n ))
		{
			size_t a = k + 2;
			while( a < j.size() && qb[j[a].pos] != T_EOL && qb[j[a].pos] != T_EOLNUM ) ++a;
			if( a >= j.size()) return;
			Ecrit w; compile_q( w, texte );
			m.push_back( Modif{ j[a].pos + j[a].taille, 0, w.o } );
			VLOG( "MUS", "%s: patched", nom );
			return;
		}
}

// Removes the bare calls to 'appel' (a line holding just that name) from
// script 'nom'.
static void patch_retire( const unsigned char *qb, const std::vector<Jeton> &j, std::vector<Modif> &m,
                          const char *nom, const char *appel )
{
	const uint32_t n = crc( nom ), a = crc( appel );
	for( size_t k = 0; k + 1 < j.size(); ++k )
		if( qb[j[k].pos] == T_SCRIPT && est_nom( qb, j[k + 1], n ))
		{
			for( size_t b = k + 2; b + 1 < j.size() && qb[j[b].pos] != T_ENDSCRIPT; ++b )
				if( est_nom( qb, j[b], a )
				 && ( qb[j[b - 1].pos] == T_EOL || qb[j[b - 1].pos] == T_EOLNUM )
				 && ( qb[j[b + 1].pos] == T_EOL || qb[j[b + 1].pos] == T_EOLNUM ))
				{
					m.push_back( Modif{ j[b].pos, j[b].taille, std::vector<unsigned char>() } );
					VLOG( "MUS", "%s: %s removed", nom, appel );
				}
			return;
		}
}

static int s_dm_rang = -1;	// patch_dm: >= 0 = only that match (0 = the first)

// Demented goal randomization: in script 'nom', each value of field 'champ'
// (an int, a name, or a string; 'vieux' = its value, NULL for any string)
// becomes <arg_N>, and a DesktopDmGoal call that sets arg_N ('appel', with
// def = the original value) goes in at the top of the script.
static void patch_dm( const unsigned char *qb, const std::vector<Jeton> &j, std::vector<Modif> &m,
                      const char *nom, const char *champ, int type, uint32_t vieux, const char *appel )
{
	const uint32_t n = crc( nom ), c = champ ? crc( champ ) : 0;
	for( size_t k = 0; k + 1 < j.size(); ++k )
		if( qb[j[k].pos] == T_SCRIPT && est_nom( qb, j[k + 1], n ))
		{
			size_t a = k + 2;
			while( a < j.size() && qb[j[a].pos] != T_EOL && qb[j[a].pos] != T_EOLNUM ) ++a;
			if( a >= j.size()) return;
			static int s_num = 0;	// arg names unique across calls (several per script)
			int num = 0, rang = 0;
			for( size_t b = k + 2; b < j.size() && qb[j[b].pos] != T_ENDSCRIPT; ++b )
			{
				const unsigned char t = qb[j[b].pos];
				if( t != type ) continue;
				// a string: vieux = crc of its text (0 = any string)
				if( type == T_CHAINE ? ( vieux != 0 && crc( (const char *)( qb + j[b].pos + 5 )) != vieux ) : ( lit32( qb + j[b].pos + 1 ) != vieux )) continue;
				if( c )
				{
					if( b < 2 || qb[j[b - 1].pos] != T_EGAL || !est_nom( qb, j[b - 2], c )) continue;
				}
				if( s_dm_rang >= 0 && rang++ != s_dm_rang ) continue;	// only the Nth of identical values
				char arg[32]; snprintf( arg, sizeof( arg ), "desktop_dm_%d", s_num++ ); ++num;
				// <arg> isn't allowed as an array element (the game's array reader
				// spins on it: froze New Jersey's load), so [ X ] goes as a whole
				const bool seul = b >= 1 && b + 1 < j.size() && qb[j[b - 1].pos] == T_TAB && qb[j[b + 1].pos] == T_FTAB;
				// one name of a longer [ A B ... ] list: the whole list goes, rebuilt
				// by DesktopDmGoal with the roll at the same index (tab/idx)
				size_t t0 = 0, t1 = 0; std::string tab; int idx = -1;
				if( !seul && type == T_NOM )
				{
					size_t a0 = b;
					while( a0 > 0 && ( qb[j[a0 - 1].pos] == T_NOM || qb[j[a0 - 1].pos] == T_EOL || qb[j[a0 - 1].pos] == T_EOLNUM )) --a0;
					size_t a1 = b;
					while( a1 + 1 < j.size() && ( qb[j[a1 + 1].pos] == T_NOM || qb[j[a1 + 1].pos] == T_EOL || qb[j[a1 + 1].pos] == T_EOLNUM )) ++a1;
					if( a0 > 0 && qb[j[a0 - 1].pos] == T_TAB && a1 + 1 < j.size() && qb[j[a1 + 1].pos] == T_FTAB )
					{
						t0 = a0 - 1; t1 = a1 + 1; idx = 0; tab = "tab = [ ";
						int n = 0;
						for( size_t e = a0; e <= a1; ++e )
						{
							if( qb[j[e].pos] != T_NOM ) continue;
							if( e == b ) idx = n;
							char v[16]; snprintf( v, sizeof( v ), "#%08x ", lit32( qb + j[e].pos + 1 )); tab += v; ++n;
						}
						char v[24]; snprintf( v, sizeof( v ), "] idx = %d", idx ); tab += v;
					}
				}
				std::string q = std::string( "DesktopDmGoal name = " ) + arg + " " + appel + ( seul ? " tableau" : "" ) + ( tab.empty() ? "" : " " + tab ) + " def = ";
				if( type == T_ENTIER ) { char v[16]; snprintf( v, sizeof( v ), "%d", (int)lit32( qb + j[b].pos + 1 )); q += v; }
				else if( type == T_NOM ) { char v[16]; snprintf( v, sizeof( v ), "#%08x", lit32( qb + j[b].pos + 1 )); q += v; }
				else q += std::string( "\"" ) + (const char *)( qb + j[b].pos + 5 ) + "\"";
				q += "\n";
				Ecrit w; compile_q( w, q.c_str());
				m.push_back( Modif{ j[a].pos + j[a].taille, 0, w.o } );
				Ecrit r; r.octet( T_ARG ); r.nom( arg );
				if( seul ) m.push_back( Modif{ j[b - 1].pos, j[b + 1].pos + j[b + 1].taille - j[b - 1].pos, r.o } );
				else if( !tab.empty())
				{
					m.push_back( Modif{ j[t0].pos, j[t1].pos + j[t1].taille - j[t0].pos, r.o } );
					b = t1;
				}
				else m.push_back( Modif{ j[b].pos, j[b].taille, r.o } );
			}
			VLOG( "MUS", "%s: %d goal values randomizable", nom, num );
			return;
		}
}

// Demented goal randomization of a 'champ = RandomRange (x,y)' (Slam City
// Jam): the range and its token go, <arg> takes their place, set by
// DesktopDmGoal (paire = (x,y)), which rolls in the range each time like the game.
static void patch_dm_paire( const unsigned char *qb, const std::vector<Jeton> &j, std::vector<Modif> &m,
                            const char *nom, const char *champ, float x, float y, const char *appel )
{
	const uint32_t n = crc( nom ), c = crc( champ );
	static int s_num = 0;
	for( size_t k = 0; k + 1 < j.size(); ++k )
		if( qb[j[k].pos] == T_SCRIPT && est_nom( qb, j[k + 1], n ))
		{
			size_t a = k + 2;
			while( a < j.size() && qb[j[a].pos] != T_EOL && qb[j[a].pos] != T_EOLNUM ) ++a;
			if( a >= j.size()) return;
			int num = 0;
			for( size_t b = k + 4; b < j.size() && qb[j[b].pos] != T_ENDSCRIPT; ++b )
			{
				if( qb[j[b].pos] != T_PAIRE || qb[j[b - 1].pos] != 48 /* RandomRange */ || qb[j[b - 2].pos] != T_EGAL || !est_nom( qb, j[b - 3], c )) continue;
				float px, py;
				memcpy( &px, qb + j[b].pos + 1, 4 ); memcpy( &py, qb + j[b].pos + 5, 4 );
				if( px != x || py != y ) continue;
				char arg[32]; snprintf( arg, sizeof( arg ), "desktop_dmp_%d", s_num++ ); ++num;
				char q[256];
				snprintf( q, sizeof( q ), "DesktopDmGoal name = %s %s paire = (%.1f,%.1f)\n", arg, appel, x, y );
				Ecrit w; compile_q( w, q );
				m.push_back( Modif{ j[a].pos + j[a].taille, 0, w.o } );
				Ecrit r; r.octet( T_ARG ); r.nom( arg );
				m.push_back( Modif{ j[b - 1].pos, j[b].pos + j[b].taille - j[b - 1].pos, r.o } );
			}
			VLOG( "MUS", "%s: %d goal ranges randomizable", nom, num );
			return;
		}
}

// Demented goal randomization for a field the goal doesn't have (a time on
// a goal that uses the default one): 'champ = <arg>' goes in at the start of
// the script's first struct (the AddGoal_X { ... } params); outside Demented
// DesktopDmGoal leaves arg unset, so the field isn't there at all.
static void patch_dm_ajout( const unsigned char *qb, const std::vector<Jeton> &j, std::vector<Modif> &m,
                            const char *nom, const char *champ, const char *appel )
{
	const uint32_t n = crc( nom );
	static int s_num = 0;
	for( size_t k = 0; k + 1 < j.size(); ++k )
		if( qb[j[k].pos] == T_SCRIPT && est_nom( qb, j[k + 1], n ))
		{
			size_t a = k + 2;
			while( a < j.size() && qb[j[a].pos] != T_EOL && qb[j[a].pos] != T_EOLNUM ) ++a;
			size_t b = a;
			while( b < j.size() && qb[j[b].pos] != T_STRUCT && qb[j[b].pos] != T_ENDSCRIPT ) ++b;
			if( a >= j.size() || b >= j.size() || qb[j[b].pos] != T_STRUCT ) return;
			char arg[32]; snprintf( arg, sizeof( arg ), "desktop_dma_%d", s_num++ );
			std::string q = std::string( "DesktopDmGoal name = " ) + arg + " " + appel + " absent\n";
			Ecrit w; compile_q( w, q.c_str());
			m.push_back( Modif{ j[a].pos + j[a].taille, 0, w.o } );
			Ecrit r; r.nom( champ ); r.octet( T_EGAL ); r.octet( T_ARG ); r.nom( arg ); r.eol();
			m.push_back( Modif{ j[b].pos + j[b].taille, 0, r.o } );
			VLOG( "MUS", "%s: %s added (Demented)", nom, champ );
			return;
		}
}

// Puts 'texte' in script 'nom' just before the first call of 'appel'.
static void patch_avant( const unsigned char *qb, const std::vector<Jeton> &j, std::vector<Modif> &m,
                         const char *nom, const char *appel, const char *texte )
{
	const uint32_t n = crc( nom ), a = crc( appel );
	for( size_t k = 0; k + 1 < j.size(); ++k )
		if( qb[j[k].pos] == T_SCRIPT && est_nom( qb, j[k + 1], n ))
		{
			for( size_t b = k + 2; b < j.size() && qb[j[b].pos] != T_ENDSCRIPT; ++b )
				if( est_nom( qb, j[b], a ) && ( qb[j[b - 1].pos] == T_EOL || qb[j[b - 1].pos] == T_EOLNUM ))
				{
					Ecrit w; compile_q( w, texte );
					m.push_back( Modif{ j[b].pos, 0, w.o } );
					return;
				}
			return;
		}
}

// Inserts 'texte' (a "case ..." block) before the first 'case valeur' of
// script 'nom' (THUG's switch has no fallthrough: a case ends at the next).
static void patch_case( const unsigned char *qb, const std::vector<Jeton> &j, std::vector<Modif> &m,
                        const char *nom, const char *valeur, const char *texte )
{
	const uint32_t n = crc( nom ), v = crc( valeur );
	for( size_t k = 0; k + 1 < j.size(); ++k )
		if( qb[j[k].pos] == T_SCRIPT && est_nom( qb, j[k + 1], n ))
		{
			for( size_t b = k + 2; b + 1 < j.size() && qb[j[b].pos] != T_ENDSCRIPT; ++b )
				if( qb[j[b].pos] == T_CASE && est_nom( qb, j[b + 1], v ))
				{
					Ecrit w; compile_q( w, texte );
					m.push_back( Modif{ j[b].pos, 0, w.o } );
					VLOG( "MUS", "%s: case %s added", nom, valeur );
					return;
				}
			VLOG( "MUS", "%s: case %s NOT found", nom, valeur );
			return;
		}
}

// The Chef's boneless goals (NY) count and name the skater's own Up + X X
// trick: a dealt Demented pro (or any pro) may have a Fastplant or Beanplant
// there (Marcus 2026-11-14). Each string in 'nom' holding "boneless" becomes
// <desktop_jN>, set at the script top by DesktopJumpSlotText.
static void patch_jump( const unsigned char *qb, const std::vector<Jeton> &j, std::vector<Modif> &m, const char *nom )
{
	const uint32_t n = crc( nom );
	static int s_num = 0;
	for( size_t k = 0; k + 1 < j.size(); ++k )
		if( qb[j[k].pos] == T_SCRIPT && est_nom( qb, j[k + 1], n ))
		{
			size_t a = k + 2;
			while( a < j.size() && qb[j[a].pos] != T_EOL && qb[j[a].pos] != T_EOLNUM ) ++a;
			if( a >= j.size()) return;
			int nb = 0;
			for( size_t b = k + 2; b < j.size() && qb[j[b].pos] != T_ENDSCRIPT; ++b )
			{
				if( qb[j[b].pos] != T_CHAINE ) continue;
				const char *t = (const char *)( qb + j[b].pos + 5 );
				if( !strstr( t, "oneless" )) continue;
				char arg[24]; snprintf( arg, sizeof( arg ), "desktop_j%d", s_num++ );
				std::string q = std::string( "DesktopJumpSlotText text = \"" ) + t + "\" out = " + arg + "\n";
				Ecrit w; compile_q( w, q.c_str());
				m.push_back( Modif{ j[a].pos + j[a].taille, 0, w.o } );
				Ecrit r; r.octet( T_ARG ); r.nom( arg );
				m.push_back( Modif{ j[b].pos, j[b].taille, r.o } );
				++nb;
			}
			VLOG( "MUS", "%s: %d boneless texts follow the jump slot", nom, nb );
			return;
		}
}

// Marcus's 13 Nov list (Demented only; DesktopDmGoal gives the originals
// back outside it): New Jersey's chapter 1-3 goals.
static void patch_dm_goals( const unsigned char *qb, const std::vector<Jeton> &j, std::vector<Modif> &m )
{
	// Eric's Challenge: the Melon (Circle+Left) is any grab slot, all three parts
	static const char *eric[] = { "NJ_AddGoal_EricChallenge1of3", "NJ_Trickspot4Trigger1", "NJ_Trickspot4Trigger2",
		"NJ_AddGoal_EricChallenge2of3", "NJ_TrickChecker_IsMelon", "NJ_AddGoal_EricChallengeReverts",
		"NJ_TS7_TrickCheck", "NJ_TS7_TrickCheckFromManual" };
	for( size_t i = 0; i < sizeof( eric ) / sizeof( eric[0] ); ++i )
		patch_dm( qb, j, m, eric[i], NULL, T_NOM, crc( "Air_CircleL" ),
			"key = 1 cles = [ Air_CircleU Air_CircleD Air_CircleL Air_CircleR Air_CircleUL Air_CircleUR Air_CircleDL Air_CircleDR ]" );
	// Impress Joey: the Kickflip (Square+Left) is any flip slot
	static const char *joey[] = { "NJ_AddGoal_TrashTrick1of3", "NJ_AddGoal_TrashTrick2of3", "NJ_TrickspotTrigger1", "NJ_TrickspotTrigger2" };
	for( size_t i = 0; i < sizeof( joey ) / sizeof( joey[0] ); ++i )
		patch_dm( qb, j, m, joey[i], NULL, T_NOM, crc( "Air_SquareL" ),
			"key = 2 cles = [ Air_SquareU Air_SquareD Air_SquareL Air_SquareR Air_SquareUL Air_SquareUR Air_SquareDL Air_SquareDR ]" );
	// Impress Muska 150,000 - 1,250,000
	static const int muska[] = { 10000, 30000, 150000 };
	for( int i = 0; i < 3; ++i ) patch_dm( qb, j, m, "NJ_AddGoal_ImpressMuska", "score", T_ENTIER, muska[i], "key = 3 lo = 150000 hi = 1250000 step = 5000" );
	// ...and the message when you ride up to him
	patch_dm( qb, j, m, "NJ_ProScore_EnterArea", "text", T_CHAINE, 0, "key = 3 lo = 150000 hi = 1250000 step = 5000 fmt = \"Score %s in front of Chad\"" );
	// Flyers for the Muska demo: 8 to all 18 in the level
	patch_dm( qb, j, m, "NJ_AddGoal_MuskaDemoFlyers", "number", T_ENTIER, 8, "key = 4 lo = 8 hi = 18" );
	// Demo the new playground setup 100,000 - 1,000,000
	static const int jeux[] = { 15000, 20000, 100000 };
	for( int i = 0; i < 3; ++i ) patch_dm( qb, j, m, "NJ_AddGoal_PlaygroundDemo", "score", T_ENTIER, jeux[i], "key = 5 lo = 100000 hi = 1000000 step = 5000" );
	patch_dm( qb, j, m, "NJ_AddGoal_PlaygroundDemo", "goal_text", T_CHAINE, 0, "key = 5 lo = 100000 hi = 1000000 step = 5000 fmt = \"Get %s points\"" );
	// Impress the Bratty Kid 150,000 - 750,000
	static const int brat[] = { 5000, 25000, 140000 };
	for( int i = 0; i < 3; ++i ) patch_dm( qb, j, m, "NJ_Addgoal_BratImpress", "score", T_ENTIER, brat[i], "key = 6 lo = 150000 hi = 750000 step = 5000" );
	patch_dm( qb, j, m, "NJ_Addgoal_BratImpress", "goal_text", T_CHAINE, 0, "key = 6 lo = 150000 hi = 750000 step = 5000 fmt = \"Get %s points    Don't touch the street\"" );
	// Beat Eric's Score: his final total 175,000 - 1,050,000, reached evenly over the minute
	patch_debut( qb, j, m, "NJ_Goal_Trickspot9_Start", "DesktopDmGoal name = score eric = start\n" );
	patch_avant( qb, j, m, "NJ_Goal_Trickspot9_Score_add", "FormatText",
		"DesktopDmGoal name = score eric = go key = 7 lo = 175000 hi = 1050000 step = 5000 time = 60.0\n" );

	// Marcus's 16 Nov list ----------------------------------------------
	// NJ: scrap metal for the tombstone maker, first part 15 - 45 s
	patch_dm( qb, j, m, "NJ_AddGoal_TombCollect", "time", T_ENTIER, 45, "key = 8 lo = 15 hi = 45 step = 5" );
	patch_dm( qb, j, m, "NJ_AddGoal_TombCollect", "time", T_ENTIER, 120, "key = 8 lo = 15 hi = 45 step = 5" );
	// NJ: train station, 5 - 10 grinds around the circle
	static const int stew[] = { 2, 3, 5 };
	for( int i = 0; i < 3; ++i ) patch_dm( qb, j, m, "NJ_AddGoal_PorkAttack", "number", T_ENTIER, stew[i], "key = 9 lo = 5 hi = 10" );
	patch_dm( qb, j, m, "NJ_AddGoal_PorkAttack", "goal_text", T_CHAINE, 0, "key = 9 lo = 5 hi = 10 fmt = \"Make Stew chase you %s times around the circle!\"" );
	// NY: High Score 150,000 - 600,000 in 15 s - 2 min
	patch_dm( qb, j, m, "NY_AddGoal_HS", "score", T_NOM, crc( "NY_HighScore_Score_Hard" ), "key = 10 lo = 150000 hi = 600000 step = 5000" );
	patch_dm( qb, j, m, "NY_AddGoal_HS", "goal_text", T_NOM, crc( "NY_HighScore_Text_Hard" ), "key = 10 lo = 150000 hi = 600000 step = 5000 fmt = \"Get a High Score: %s points\"" );
	patch_dm_ajout( qb, j, m, "NY_AddGoal_HS", "time", "key = 11 lo = 15 hi = 120 step = 5" );
	// NY: Hold-grind combos, 1 - 4 rounds of Sick's 30 s
	patch_dm( qb, j, m, "NY_AddGoal_HoldGrindTetris", "time", T_ENTIER, 30, "key = 12 lo = 1 hi = 4 mul = 30" );
	patch_dm( qb, j, m, "NY_AddGoal_HoldGrindTetris", "time_to_stop_adding_tricks", T_ENTIER, 29, "key = 12 lo = 1 hi = 4 mul = 30 plus = -1" );
	// NY: help the student, 30 s - 2 min
	patch_dm_ajout( qb, j, m, "NY_AddGoal_NYUHottie", "time", "key = 13 lo = 30 hi = 120 step = 5" );
	// NY: kill 5 famous skatespots, 1x - 10x each score, 15 s - 2 min each
	static const struct { const char *s, *sc, *tx, *fmt; int lo; } spots[] = {
		{ "NY_AddGoal_KillPY", "NY_KillPY_Score_Hard", "NY_KillPY_Text_Hard", "Score %s points at the Pyramid Ledges.", 5000 },
		{ "NY_AddGoal_Kill77", "NY_Kill77_Score_Hard", "NY_Kill77_Text_Hard", "Score %s points in 78 Water", 10000 },
		{ "NY_AddGoal_KillWaterfront", "NY_KillWaterfront_Score_Hard", "NY_KillWaterfront_Text_Hard", "Score %s points in the Waterfront", 20000 },
		{ "NY_AddGoal_KillVet", "NY_KillVet_Score_Hard", "NY_KillVet_Text_Hard", "Score %s points in the Vet", 30000 },
		{ "NY_AddGoal_KillBanks", "NY_KillBanks_Score_Hard", "NY_KillBanks_Text_Hard", "Score %s points in the Brooklyn Banks.", 40000 } };
	for( int i = 0; i < 5; ++i )
	{
		char a[160], t[200], h[64];
		snprintf( a, sizeof( a ), "key = %d lo = %d hi = %d step = 1000", 14 + i, spots[i].lo, spots[i].lo * 10 );
		snprintf( t, sizeof( t ), "%s fmt = \"%s\"", a, spots[i].fmt );
		snprintf( h, sizeof( h ), "key = %d lo = 15 hi = 120 step = 5", 19 + i );
		patch_dm( qb, j, m, spots[i].s, "score", T_NOM, crc( spots[i].sc ), a );
		patch_dm( qb, j, m, spots[i].s, "goal_text", T_NOM, crc( spots[i].tx ), t );
		patch_dm_ajout( qb, j, m, spots[i].s, "time", h );
	}
	// NY: Stacy's relative 200,000 - 1,200,000
	patch_dm( qb, j, m, "NY_AddGoal_RelativeBoss", "score", T_NOM, crc( "NY_RelativeBoss_Score_Hard" ), "key = 24 lo = 200000 hi = 1200000 step = 5000" );
	patch_dm( qb, j, m, "NY_AddGoal_RelativeBoss", "goal_text", T_NOM, crc( "NY_RelativeBoss_Text_Hard" ),
		"key = 24 lo = 200000 hi = 1200000 step = 5000 fmt = \"Get a High Score: %s points inside the building\"" );
	// NY: find the punks who stole the decks, 45 s - 3 min
	patch_dm( qb, j, m, "NY_AddGoal_DeliverDecks", "time", T_ENTIER, 180, "key = 25 lo = 45 hi = 180 step = 5" );
	// Tampa: stickers, just "Remove 5 stickers", 45 s - 2 min
	patch_dm( qb, j, m, "FL_AddGoal_Gap2", "goal_text", T_CHAINE, 0, "key = 26 fmt = \"Remove 5 stickers\"" );
	patch_dm_ajout( qb, j, m, "FL_AddGoal_Gap2", "time", "key = 27 lo = 45 hi = 120 step = 5" );
	// Tampa: donuts 10 s - 1 min
	patch_dm( qb, j, m, "FL_AddGoal_Collect", "time", T_ENTIER, 60, "key = 28 lo = 10 hi = 60 step = 5" );
	// Tampa: private eye's awning transfer, Sick's Japan (Circle+UpLeft) is any grab slot
	static const char *awning[] = { "FL_AddGoal_Counter2", "FL_Gap_LapDance1", "FL_Gap_LapDance2" };
	for( int i = 0; i < 3; ++i )
		patch_dm( qb, j, m, awning[i], NULL, T_NOM, crc( "Air_CircleUL" ),
			"key = 29 cles = [ Air_CircleU Air_CircleD Air_CircleL Air_CircleR Air_CircleUL Air_CircleUR Air_CircleDL Air_CircleDR ]" );
	// Tampa: Andrew's 3 best combos, 1x - 10x
	for( int i = 0; i < 3; ++i )
	{
		char n[40], a[120], t[160], sp[24];
		snprintf( n, sizeof( n ), "FL_HORSE_Hard_Score%d", i + 1 );
		snprintf( a, sizeof( a ), "key = %d lo = %d hi = %d step = 5000", 30 + i, ( 3 + i ) * 10000, ( 3 + i ) * 100000 );
		patch_dm( qb, j, m, "FL_AddGoal_Horse", "score", T_NOM, crc( n ), a );
		snprintf( n, sizeof( n ), "FL_HORSE_Hard_Text%d", i + 1 );
		snprintf( t, sizeof( t ), "%s fmt = \"%%s points\"", a );
		snprintf( sp, sizeof( sp ), "fl_horse_spot0%d", i + 1 );
		patch_dm( qb, j, m, sp, "text", T_NOM, crc( n ), t );
	}
	// Contests: Sick's medal scores x the chapter number (Marcus: every chapter they're in)
	static const char *comps[][2] = { { "FL_AddGoal_StreetComp", "FL_StreetComp_Hard_" }, { "FL_Addgoal_VertComp", "FL_VertComp_Hard_" },
		{ "HI_Addgoal_LuauComp", "HI_Luau_Comp_Hard_" } };
	static const char *medal[][2] = { { "gold_score", "GoldScore" }, { "silver_score", "SilverScore" }, { "bronze_score", "BronzeScore" } };
	for( int c = 0; c < 3; ++c )
		for( int k = 0; k < 3; ++k )
		{
			char n[64]; snprintf( n, sizeof( n ), "%s%s", comps[c][1], medal[k][1] );
			patch_dm( qb, j, m, comps[c][0], medal[k][0], T_NOM, crc( n ), "chap" );
		}
	// Tampa: SPoT roof, part 1 text only; part 2 300,000 - 1,200,000 in 1 - 2 min
	patch_dm( qb, j, m, "FL_AddGoal_SPoTRoof", "goal_text", T_CHAINE, 0, "key = 33 fmt = \"Get onto the roof of SPoT.\"" );
	patch_dm( qb, j, m, "FL_AddGoal_SPoTRoof_GenericScore", "score", T_NOM, crc( "FL_GenericScore_Hard_Score" ), "key = 34 lo = 300000 hi = 1200000 step = 5000" );
	patch_dm( qb, j, m, "FL_AddGoal_SPoTRoof_GenericScore", "goal_text", T_NOM, crc( "FL_GenericScore_Hard_Text" ),
		"key = 34 lo = 300000 hi = 1200000 step = 5000 fmt = \"Let's see you beat %s!\"" );
	patch_dm_ajout( qb, j, m, "FL_AddGoal_SPoTRoof_GenericScore", "time", "key = 35 lo = 60 hi = 120 step = 5" );
	// Tampa: best trick contest, each landed trick of the others scores
	// between Sick's low end and its high end x the chapter number
	static const char *bt[][2] = { { "FL_Goal_BestTrick_Eric_Score_add", "FL_BestTrick_Eric_Hard_Range2" },
		{ "FL_Goal_BestTrick_Ron_Score_add", "FL_BestTrick_Skater_Hard_Range2" }, { "FL_Goal_BestTrick_Johnny_Score_add", "FL_BestTrick_Skater_Hard_Range2" },
		{ "FL_Goal_BestTrick_Chicken_Score_add", "FL_BestTrick_Skater_Hard_Range2" }, { "FL_Goal_BestTrick_Raven_Score_add", "FL_BestTrick_Skater_Hard_Range2" },
		{ "FL_Goal_BestTrick2_Score_add", "FL_BestTrick2_Hard_HighRange2" }, { "FL_Goal_BestTrick2_Score_add", "FL_BestTrick2_Hard_MidRange2" },
		{ "FL_Goal_BestTrick2_Score_add", "FL_BestTrick2_Hard_LowRange2" } };
	for( size_t i = 0; i < sizeof( bt ) / sizeof( bt[0] ); ++i ) patch_dm( qb, j, m, bt[i][0], "b", T_NOM, crc( bt[i][1] ), "chap" );

	// Marcus's 18 Nov list (San Diego to New Jersey's last chapters) ------
	#define DM_FLIPS "cles = [ Air_SquareU Air_SquareD Air_SquareL Air_SquareR Air_SquareUL Air_SquareUR Air_SquareDL Air_SquareDR ]"
	#define DM_GRABS "cles = [ Air_CircleU Air_CircleD Air_CircleL Air_CircleR Air_CircleUL Air_CircleUR Air_CircleDL Air_CircleDR ]"
	char a[400];
	// SD: Flip the Big Stairs, each photo a random flip slot (photos 2-4 double taps)
	patch_dm( qb, j, m, "SD_AddGoal_Gap", NULL, T_NOM, crc( "Air_SquareR" ), "key = 36 " DM_FLIPS );
	static const struct { const char *ajout, *intro, *combo, *texte, *fin; } photos[] = {
		{ "SD_AddGoal_Gap2", "SD_Gap2_Intro", "Air_SquareL", "%t \\n(\\b6 + \\b1 + \\b1)\\n over the stairs", "over the stairs" },
		{ "SD_AddGoal_Gap3", "SD_Gap3_Intro", "Air_SquareU", "%t \\n(\\b7 + \\b1 + \\b1)\\n over the stairs", "over the stairs" },
		{ "SD_AddGoal_Gap4", "SD_Gap4_Intro", "Air_SquareDL", "%t \\n(\\bc + \\b1 + \\b1)\\n over the stairs", "over the stairs" },
		// Air Out the Atrium, random grab slots (the last part checks Circle+Down whatever its list says)
		{ "SD_AddGoal_Gap6", "SD_Gap6_Intro", "Air_CircleR", "%t \\n(\\b5 + \\b2 + \\b2)\\n over the Atrium Gap", "over the Atrium Gap" },
		{ "SD_AddGoal_Gap7", "SD_Gap7_Intro", "Air_CircleU", "%t \\n(\\b7 + \\b2 + \\b2)\\n over the Atrium Gap", "over the Atrium Gap" },
		{ "SD_AddGoal_Gap8", "SD_Gap8_Intro", "Air_CircleD", "%t \\n(\\b4 + \\b2 + \\b2)\\n over the Atrium Gap", "over the Atrium Gap" } };
	for( int i = 0; i < 6; ++i )
	{
		const bool flip = i < 3;
		const int cle = 37 + i;
		const char *cles = flip ? DM_FLIPS : DM_GRABS;
		snprintf( a, sizeof( a ), "key = %d %s", cle, cles );
		// photo 4 of the atrium lists Circle+Left but checks Circle+Down
		patch_dm( qb, j, m, photos[i].ajout, NULL, T_NOM, crc( i == 5 ? "Air_CircleL" : photos[i].combo ), a );
		patch_dm( qb, j, m, photos[i].intro, NULL, T_NOM, crc( photos[i].combo ), a );
		patch_dm( qb, j, m, flip ? "SD_StartGap_MOH_Stairs" : "SD_StartGap_Atrium", NULL, T_NOM, crc( photos[i].combo ), a );
		char t[400];
		snprintf( t, sizeof( t ), "%s carte = goal_tetris_trick_text_double_tap fmt = \"%%t \\n(%%k)\\n %s\"", a, photos[i].fin );
		patch_dm( qb, j, m, photos[i].intro, NULL, T_CHAINE, crc( photos[i].texte ), t );
	}
	patch_dm( qb, j, m, "SD_AddGoal_Gap5", NULL, T_NOM, crc( "Air_CircleL" ), "key = 43 " DM_GRABS );
	// Daredevil High Line 5 s - 1 min
	patch_dm_ajout( qb, j, m, "SD_AddGoal_Collect", "time", "key = 44 lo = 5 hi = 60 step = 5" );
	// Rooftop Technician: Sick's flip (Square+DownRight) any flip slot, 5 s - 1 min
	patch_dm( qb, j, m, "SD_AddGoal_Gap9", NULL, T_NOM, crc( "Air_SquareDR" ), "key = 45 " DM_FLIPS );
	patch_dm( qb, j, m, "SD_EndGap_BB_Sawhorse", NULL, T_NOM, crc( "Air_SquareDR" ), "key = 45 " DM_FLIPS );
	patch_dm( qb, j, m, "SD_AddGoal_Gap9", "time", T_ENTIER, 120, "key = 46 lo = 5 hi = 60 step = 5" );
	// Let's Get This Party Started 30 s - 2 min, No Band 45 s - 1:30
	patch_dm( qb, j, m, "SD_AddGoal_Gaps11", "time", T_ENTIER, 180, "key = 47 lo = 30 hi = 120 step = 5" );
	patch_dm_ajout( qb, j, m, "SD_AddGoal_Collect2", "time", "key = 48 lo = 45 hi = 90 step = 5" );
	// No One Likes a Dude Festival: combo 100,000 - 1,200,000, big score 150,000 - 1,300,000
	patch_dm( qb, j, m, "SD_AddGoal_HighCombo2", "score", T_NOM, crc( "SD_HC2_Hard" ), "key = 49 lo = 100000 hi = 1200000 step = 5000" );
	patch_dm( qb, j, m, "SD_AddGoal_HighCombo2", "goal_text", T_NOM, crc( "SD_HC2_Hard_Text" ), "key = 49 lo = 100000 hi = 1200000 step = 5000 fmt = \"Show me a %s point combo\"" );
	patch_dm( qb, j, m, "SD_AddGoal_HighScore", "score", T_NOM, crc( "SD_HS_Hard" ), "key = 50 lo = 150000 hi = 1300000 step = 5000" );
	patch_dm( qb, j, m, "SD_AddGoal_HighScore", "goal_text", T_NOM, crc( "SD_HS_Hard_Text" ), "key = 50 lo = 150000 hi = 1300000 step = 5000 fmt = \"Show me a big score!\\n%s points\"" );
	// Acid Drop the Two Towers 10 s - 1 min, Round Up the Posse 45 s - 1:30
	patch_dm( qb, j, m, "SD_AddGoal_Gap10", "time", T_ENTIER, 120, "key = 51 lo = 10 hi = 60 step = 5" );
	patch_dm( qb, j, m, "SD_AddGoal_Collect3", "time", T_ENTIER, 120, "key = 52 lo = 45 hi = 90 step = 5" );
	// 3 Is No Crowd 50,000 - 650,000; stickers 5 - 30 s; demo high score 200,000 - 2,600,000
	patch_dm( qb, j, m, "SD_AddGoal_HighCombo", "score", T_NOM, crc( "SD_HC_Hard" ), "key = 53 lo = 50000 hi = 650000 step = 5000" );
	patch_dm( qb, j, m, "SD_AddGoal_HighCombo", "goal_text", T_NOM, crc( "SD_HC_Hard_Text" ), "key = 53 lo = 50000 hi = 650000 step = 5000 fmt = \"Let's see a %s point combo\"" );
	patch_dm( qb, j, m, "SD_AddGoal_Counter3", "time", T_ENTIER, 30, "key = 54 lo = 5 hi = 30 step = 5" );
	patch_dm( qb, j, m, "SD_AddGoal_ProScore", "score", T_NOM, crc( "SD_PS_Hard" ), "key = 55 lo = 200000 hi = 2600000 step = 5000" );
	patch_dm( qb, j, m, "SD_AddGoal_ProScore", "goal_text", T_NOM, crc( "SD_PS_Hard_Text" ), "key = 55 lo = 200000 hi = 2600000 step = 5000 fmt = \"Get a High Score to impress the media. %s points\"" );

	// HI: Wedding Guest, each of the 4 photos its own flip slot (no repeats)
	patch_dm( qb, j, m, "HI_AddGoal_WeddingGuest", NULL, T_NOM, crc( "Air_SquareL" ), "key = 56 tout " DM_FLIPS );
	// Impress the girls: combos 25,000 - 375,000
	patch_dm( qb, j, m, "HI_Bikini_Dummy_Got_Trick", NULL, T_NOM, crc( "HI_ImpressGirls_Hard_Score" ), "key = 57 lo = 25000 hi = 375000 step = 5000" );
	patch_dm( qb, j, m, "HI_AddGoal_Counter", "goal_text", T_NOM, crc( "HI_ImpressGirls_Hard_Text" ),
		"key = 57 lo = 25000 hi = 375000 step = 5000 fmt = \"Impress 3 groups of bikini girls\\nwith %s combos\"" );
	// Off The Walls, Kill Wallows, Island Liptrick Tour 1 - 2 min; Climb the Hotel 30 s - 1 min
	patch_dm_ajout( qb, j, m, "HI_AddGoal_OTW_Manual", "time", "key = 58 lo = 60 hi = 120 step = 5" );
	patch_dm_ajout( qb, j, m, "HI_AddGoal_KillWallows", "time", "key = 59 lo = 60 hi = 120 step = 5" );
	patch_dm( qb, j, m, "HI_AddGoal_Liptricks", "time", T_ENTIER, 120, "key = 60 lo = 60 hi = 120 step = 5" );
	patch_dm( qb, j, m, "HI_AddGoal_SurfriderRoof", "time", T_ENTIER, 60, "key = 61 lo = 30 hi = 60 step = 5" );
	// Craziest Footage Ever, the roof: 500,000 - 8,000,000 (the McTwist stays, see DesktopDementedSlotTricks)
	patch_dm( qb, j, m, "HI_AddGoal_GenericScore", "score", T_NOM, crc( "HI_GenericScore_Hard_Score" ), "key = 62 lo = 500000 hi = 8000000 step = 10000" );
	patch_dm( qb, j, m, "HI_AddGoal_GenericScore", "goal_text", T_NOM, crc( "HI_GenericScore_Hard_Text" ),
		"key = 62 lo = 500000 hi = 8000000 step = 10000 fmt = \"Get %s points here on the roof\"" );

	// Vancouver: Bust Some Flatland part 2, manual combo 10,000 - 170,000
	patch_dm( qb, j, m, "VC_Gaps2_Enter_Flatland_spawned", NULL, T_ENTIER, 10000, "key = 63 lo = 10000 hi = 170000 step = 5000" );
	patch_dm( qb, j, m, "VC_Gaps2_Checkscore", NULL, T_ENTIER, 10000, "key = 63 lo = 10000 hi = 170000 step = 5000" );
	patch_dm( qb, j, m, "VC_AddGoal_HawkBowl", "goal_text", T_CHAINE, crc( "Get 10,000 points in a manual combo \\n\\b7 \\b4 to enter manual" ),
		"key = 63 lo = 10000 hi = 170000 step = 5000 fmt = \"Get %s points in a manual combo \\n\\b7 \\b4 to enter manual\"" );
	// Slam City Fan 10 s - 1 min, Impress the Reporter 500,000 - 8,000,000, guest passes combo 10 s - 1 min
	patch_dm_ajout( qb, j, m, "VC_AddGoal_ComboCollect", "time", "key = 64 lo = 10 hi = 60 step = 5" );
	patch_dm( qb, j, m, "VC_AddGoal_Reporter", "score", T_ENTIER, 500000, "key = 65 lo = 500000 hi = 8000000 step = 10000" );
	patch_dm( qb, j, m, "VC_AddGoal_Reporter", "goal_text", T_CHAINE, crc( "Get 500,000 points" ), "key = 65 lo = 500000 hi = 8000000 step = 10000 fmt = \"Get %s points\"" );
	patch_dm( qb, j, m, "VC_AddGoal_Collect", "time", T_ENTIER, 60, "key = 66 lo = 10 hi = 60 step = 5" );
	// ADIO 10 s - 1 min, Vans 10,000 - 190,000, Circa 10 - 30 s
	patch_dm_ajout( qb, j, m, "VC_AddGoal_ADIO", "time", "key = 67 lo = 10 hi = 60 step = 5" );
	patch_dm( qb, j, m, "VC_Goal_Vans_CheckScore", NULL, T_ENTIER, 10000, "key = 68 lo = 10000 hi = 190000 step = 5000" );
	patch_dm( qb, j, m, "VC_Goal_Vans_inCombo", NULL, T_CHAINE, crc( " Crowd Active - Score 10,000 ! " ), "key = 68 lo = 10000 hi = 190000 step = 5000 fmt = \" Crowd Active - Score %s ! \"" );
	patch_dm( qb, j, m, "VC_AddGoal_VANS", "goal_text", T_CHAINE, crc( "Find and Impress the kids with 10,000 points" ),
		"key = 68 lo = 10000 hi = 190000 step = 5000 fmt = \"Find and Impress the kids with %s points\"" );
	patch_dm_ajout( qb, j, m, "VC_AddGoal_Circa", "time", "key = 69 lo = 10 hi = 30 step = 5" );
	// Es score spots: 100,000 - 1,900,000, 200,000 - 3,800,000, 300,000 - 5,700,000
	static const struct { int vieux, rang, lo; const char *spot, *texte; } es[] = {
		{ 100000, 0, 100000, "VC_horse_spot01", "100,000 points" }, { 200000, 0, 200000, "VC_horse_spot02", "200,000 points" },
		{ 200000, 1, 300000, "VC_horse_spot03", "200,000 points" } };
	for( int i = 0; i < 3; ++i )
	{
		snprintf( a, sizeof( a ), "key = %d lo = %d hi = %d step = 10000", 70 + i, es[i].lo, es[i].lo * 19 );
		s_dm_rang = es[i].rang;
		patch_dm( qb, j, m, "VC_AddGoal_Emerica", "score", T_ENTIER, es[i].vieux, a );
		s_dm_rang = -1;
		char t[200]; snprintf( t, sizeof( t ), "%s fmt = \"%%s points\"", a );
		patch_dm( qb, j, m, es[i].spot, "text", T_CHAINE, crc( es[i].texte ), t );
	}

	// Slam City Jam contests: Sick's ranges x the chapter number; Best of Show:
	// Eric's range, its top end x the chapter number
	static const struct { const char *s; float x, y; const char *champ; } scj[] = {
		{ "SJ_AddGoal_Competition", 390000, 410000, "gold_score" }, { "SJ_AddGoal_Competition", 280000, 290000, "silver_score" },
		{ "SJ_AddGoal_Competition", 150000, 160000, "bronze_score" }, { "SJ_AddGoal_Competition02", 390000, 410000, "gold_score" },
		{ "SJ_AddGoal_Competition02", 280000, 290000, "silver_score" }, { "SJ_AddGoal_Competition02", 150000, 160000, "bronze_score" } };
	for( int i = 0; i < 6; ++i ) patch_dm_paire( qb, j, m, scj[i].s, scj[i].champ, scj[i].x, scj[i].y, "chap" );
	patch_dm_paire( qb, j, m, "SJ_Goal_Trickspot4_Start", "goal_score", 90000, 120000, "chap haut" );

	// Moscow: Blind Big Brother 5 - 20 s, caveman tank combo 60,000 - 1,200,000, distract the guards 5 - 35 s
	patch_dm( qb, j, m, "RU_AddGoal_race2", "time", T_ENTIER, 20, "key = 73 lo = 5 hi = 20 step = 1" );
	patch_dm( qb, j, m, "RU_AddGoal_trickspot", "score", T_ENTIER, 60000, "key = 74 lo = 60000 hi = 1200000 step = 5000" );
	patch_dm( qb, j, m, "RU_AddGoal_trickspot", "goal_text", T_CHAINE, crc( "Caveman a tank in a 60,000 point combo" ),
		"key = 74 lo = 60000 hi = 1200000 step = 5000 fmt = \"Caveman a tank in a %s point combo\"" );
	patch_dm( qb, j, m, "RU_Addgoal_Collect", "time", T_ENTIER, 35, "key = 75 lo = 5 hi = 35 step = 5" );
	// ratings 400,000 - 2,000,000, circus act manual 30,000 - 120,000, gap hunting 10 s - 1 min
	patch_dm( qb, j, m, "RU_AddGoal_SweepsWeek", "score", T_ENTIER, 400000, "key = 76 lo = 400000 hi = 2000000 step = 5000" );
	patch_dm( qb, j, m, "RU_AddGoal_SweepsWeek", "goal_text", T_CHAINE, crc( "Get 400,000 ratings points total" ),
		"key = 76 lo = 400000 hi = 2000000 step = 5000 fmt = \"Get %s ratings points total\"" );
	patch_dm( qb, j, m, "RU_AddGoal_gaps2", "score", T_ENTIER, 30000, "key = 77 lo = 30000 hi = 120000 step = 5000" );
	patch_dm( qb, j, m, "RU_AddGoal_gaps2", "goal_text", T_CHAINE, crc( "Get 30,000 points in a manual combo" ),
		"key = 77 lo = 30000 hi = 120000 step = 5000 fmt = \"Get %s points in a manual combo\"" );
	patch_dm( qb, j, m, "RU_Addgoal_gaphunt", "time", T_ENTIER, 120, "key = 78 lo = 10 hi = 60 step = 5" );
	// warm up 90,000 - 1,890,000, double dome 20,000 - 420,000, hangover cure 45 s - 1:30
	patch_dm( qb, j, m, "RU_AddGoal_hawkchallenge", "score", T_ENTIER, 90000, "key = 79 lo = 90000 hi = 1890000 step = 5000" );
	patch_dm( qb, j, m, "RU_AddGoal_hawkchallenge", "goal_text", T_CHAINE, crc( "Get 90,000 points" ), "key = 79 lo = 90000 hi = 1890000 step = 5000 fmt = \"Get %s points\"" );
	patch_dm( qb, j, m, "RU_Addgoal_genericscore2", "winscore", T_ENTIER, 20000, "key = 80 lo = 20000 hi = 420000 step = 5000" );
	patch_dm( qb, j, m, "RU_Addgoal_genericscore2", "goal_text", T_CHAINE, crc( "Get 20,000 in Doubles Tricks" ),
		"key = 80 lo = 20000 hi = 420000 step = 5000 fmt = \"Get %s in Doubles Tricks\"" );
	patch_dm( qb, j, m, "RU_AddGoal_Race5", "time", T_ENTIER, 110, "key = 81 lo = 45 hi = 90 step = 5" );

	// New Jersey: combo the city 24 - all 29 markers, Score Big 800,000 - 19,200,000,
	// Tear Up Eric's Best Line 1:00 - 1:30
	patch_dm( qb, j, m, "NJ_AddGoal_Film_Combo", "number", T_ENTIER, 24, "key = 82 lo = 24 hi = 29" );
	patch_dm( qb, j, m, "NJ_AddGoal_Film_GenericScore", "score", T_ENTIER, 800000, "key = 83 lo = 800000 hi = 19200000 step = 10000" );
	patch_dm( qb, j, m, "NJ_AddGoal_Film_GenericScore", "goal_text", T_CHAINE, crc( "Score 800,000 points" ), "key = 83 lo = 800000 hi = 19200000 step = 10000 fmt = \"Score %s points\"" );
	patch_dm( qb, j, m, "NJ_AddGoal_Whup_Eric", "time", T_ENTIER, 90, "key = 84 lo = 60 hi = 90 step = 5" );
	#undef DM_FLIPS
	#undef DM_GRABS
}

// Imported levels (desktop): THPS4's levels, converted to THUG files by
// desktop/tools/thps4_to_thug.py into Data\\levels\\<L>. levels.qb gets a
// level struct and load script for each (level numbers past THUG's own; no
// scene .pre, so the loose .xbx files load; THPS4's lighting; NJ.pre for its
// terrain sounds, which THUG keeps in each level's .pre); gamemenu.qb lists
// them in the level select with THUG's own levels, ahead of Created Park
// (Marcus's call: real names, not with the secret levels). Their startup
// scripts run (they load the level's sounds, shipped as loose .wav by the
// converter) and so do their THPS4 goals (TH4_Goals_<L>); setup scripts
// don't yet, they call THPS4 functions.
// A level whose files aren't installed is left out of the list.
struct NiveauTH4 { const char *dossier, *nom; int numero; const char *startup, *lumieres; };
static const NiveauTH4 s_niveaux_th4[] = {
	{ "Sch", "College", 22, "sch_Startup",
	  "ambient_red = 72 ambient_green = 72 ambient_blue = 72 ambient_mod_factor = 0.2 heading_0 = -30 pitch_0 = -60 red_0 = 110 green_0 = 110 blue_0 = 105 mod_factor_0 = 0.8 heading_1 = 200 pitch_1 = 33 red_1 = 23 green_1 = 24 blue_1 = 30 mod_factor_1 = 0.1 fog_red = 0 fog_green = 0 fog_blue = 0 fog_alpha = 0 fog_dist = 0" },
	{ "SF2", "San Francisco (THPS4)", 23, "sf2_Startup",
	  "ambient_red = 69 ambient_green = 72 ambient_blue = 79 ambient_mod_factor = 0.3 heading_0 = -50 pitch_0 = -127 red_0 = 130 green_0 = 120 blue_0 = 97 mod_factor_0 = 1.4 heading_1 = 50 pitch_1 = -117 red_1 = 55 green_1 = 58 blue_1 = 61 mod_factor_1 = 0.2 fog_red = 0 fog_green = 0 fog_blue = 0 fog_alpha = 0 fog_dist = 0" },
	{ "Alc", "Alcatraz", 24, "ALC_Startup",
	  "ambient_red = 69 ambient_green = 72 ambient_blue = 79 ambient_mod_factor = 0.3 heading_0 = 120 pitch_0 = -127 red_0 = 130 green_0 = 120 blue_0 = 97 mod_factor_0 = 1.4 heading_1 = -45 pitch_1 = -110 red_1 = 58 green_1 = 62 blue_1 = 66 mod_factor_1 = 0.1 fog_red = 0 fog_green = 0 fog_blue = 0 fog_alpha = 0 fog_dist = 0" },
	{ "Kon", "Kona", 25, "KON_Startup",
	  "ambient_red = 72 ambient_green = 72 ambient_blue = 72 ambient_mod_factor = 0.2 heading_0 = -30 pitch_0 = -60 red_0 = 110 green_0 = 110 blue_0 = 105 mod_factor_0 = 0.8 heading_1 = 200 pitch_1 = 33 red_1 = 23 green_1 = 24 blue_1 = 30 mod_factor_1 = 0.1 fog_red = 0 fog_green = 0 fog_blue = 0 fog_alpha = 0 fog_dist = 0" },
	{ "Jnk", "Shipyard", 26, "JNK_Startup",
	  "ambient_red = 72 ambient_green = 72 ambient_blue = 72 ambient_mod_factor = 0.5 heading_0 = 90 pitch_0 = -60 red_0 = 75 green_0 = 75 blue_0 = 75 mod_factor_0 = 0.7 heading_1 = 0 pitch_1 = -90 red_1 = 0 green_1 = 0 blue_1 = 0 mod_factor_1 = 1 fog_red = 0 fog_green = 0 fog_blue = 0 fog_alpha = 0 fog_dist = 0" },
	{ "Lon", "London", 27, "Lon_Startup",
	  "ambient_red = 73 ambient_green = 73 ambient_blue = 73 ambient_mod_factor = 0.2 heading_0 = -30 pitch_0 = -60 red_0 = 110 green_0 = 110 blue_0 = 105 mod_factor_0 = 0.8 heading_1 = 200 pitch_1 = 33 red_1 = 22 green_1 = 23 blue_1 = 30 mod_factor_1 = 0.1 fog_red = 0 fog_green = 0 fog_blue = 0 fog_alpha = 0 fog_dist = 0" },
	{ "Zoo", "Zoo", 28, "zoo_Startup",
	  "ambient_red = 72 ambient_green = 72 ambient_blue = 72 ambient_mod_factor = 0.2 heading_0 = -30 pitch_0 = -60 red_0 = 110 green_0 = 110 blue_0 = 105 mod_factor_0 = 0.8 heading_1 = 200 pitch_1 = 33 red_1 = 24 green_1 = 25 blue_1 = 30 mod_factor_1 = 0.1 fog_red = 0 fog_green = 0 fog_blue = 0 fog_alpha = 0 fog_dist = 0" },
	{ "Cnv", "Carnival", 29, "Cnv_Startup",
	  "ambient_red = 72 ambient_green = 72 ambient_blue = 72 ambient_mod_factor = 0.5 heading_0 = 90 pitch_0 = -60 red_0 = 75 green_0 = 75 blue_0 = 75 mod_factor_0 = 0.7 heading_1 = 0 pitch_1 = -90 red_1 = 0 green_1 = 0 blue_1 = 0 mod_factor_1 = 1 fog_red = 0 fog_green = 0 fog_blue = 0 fog_alpha = 0 fog_dist = 0" },
	{ "Hof", "Chicago (MHPBMX2)", 31, "hof_Startup",
	  "ambient_red = 72 ambient_green = 72 ambient_blue = 72 ambient_mod_factor = 0.5 heading_0 = 90 pitch_0 = -60 red_0 = 75 green_0 = 75 blue_0 = 75 mod_factor_0 = 0.7 heading_1 = 0 pitch_1 = -90 red_1 = 0 green_1 = 0 blue_1 = 0 mod_factor_1 = 1 fog_red = 0 fog_green = 0 fog_blue = 0 fog_alpha = 0 fog_dist = 0" },
	// THPS1-3 levels from ReTHAWed (desktop/tools/thaw_level_to_thug.py),
	// folders rt_<zone>: no startup script; sky rt_<zone>_Sky when converted. Free
	// skate only for now (not in THUG's story level select).
	{ "rt_ware", "Warehouse", 32, NULL,
	  "ambient_red = 72 ambient_green = 72 ambient_blue = 72 ambient_mod_factor = 0.5 heading_0 = 90 pitch_0 = -60 red_0 = 75 green_0 = 75 blue_0 = 75 mod_factor_0 = 0.7 heading_1 = 0 pitch_1 = -90 red_1 = 0 green_1 = 0 blue_1 = 0 mod_factor_1 = 1 fog_red = 0 fog_green = 0 fog_blue = 0 fog_alpha = 0 fog_dist = 0" },
	{ "rt_burn", "Burnside", 35, NULL,
	  "ambient_red = 72 ambient_green = 72 ambient_blue = 72 ambient_mod_factor = 0.2 heading_0 = -30 pitch_0 = -60 red_0 = 110 green_0 = 110 blue_0 = 105 mod_factor_0 = 0.8 heading_1 = 200 pitch_1 = 33 red_1 = 23 green_1 = 24 blue_1 = 30 mod_factor_1 = 0.1 fog_red = 0 fog_green = 0 fog_blue = 0 fog_alpha = 0 fog_dist = 0" },
	{ "rt_ros", "Roswell", 36, NULL,
	  "ambient_red = 72 ambient_green = 72 ambient_blue = 72 ambient_mod_factor = 0.2 heading_0 = -30 pitch_0 = -60 red_0 = 110 green_0 = 110 blue_0 = 105 mod_factor_0 = 0.8 heading_1 = 200 pitch_1 = 33 red_1 = 23 green_1 = 24 blue_1 = 30 mod_factor_1 = 0.1 fog_red = 0 fog_green = 0 fog_blue = 0 fog_alpha = 0 fog_dist = 0" },
	// 2026-12-01: the rest of ReTHAWed's THPS1-3 levels (THPS1 Mall, Chicago,
	// Minneapolis; THPS2; THPS3). Save slots go to 64 (skatercareer.h).
	// Hangar, School II, Venice, Philadelphia, School and Downhill Jam are left
	// out: THUG ships its own (Old Hangar, School II, Old Venice, Old Philly, Old
	// School, Old Downhill Jam), as it does Slam City Jam. 33/34 stay unused.
	{ "rt_ma", "The Mall", 37, NULL,
	  "ambient_red = 72 ambient_green = 72 ambient_blue = 72 ambient_mod_factor = 0.2 heading_0 = -30 pitch_0 = -60 red_0 = 110 green_0 = 110 blue_0 = 105 mod_factor_0 = 0.8 heading_1 = 200 pitch_1 = 33 red_1 = 23 green_1 = 24 blue_1 = 30 mod_factor_1 = 0.1 fog_red = 0 fog_green = 0 fog_blue = 0 fog_alpha = 0 fog_dist = 0" },
	{ "rt_ch", "Chicago", 38, NULL,
	  "ambient_red = 72 ambient_green = 72 ambient_blue = 72 ambient_mod_factor = 0.2 heading_0 = -30 pitch_0 = -60 red_0 = 110 green_0 = 110 blue_0 = 105 mod_factor_0 = 0.8 heading_1 = 200 pitch_1 = 33 red_1 = 23 green_1 = 24 blue_1 = 30 mod_factor_1 = 0.1 fog_red = 0 fog_green = 0 fog_blue = 0 fog_alpha = 0 fog_dist = 0" },
	{ "rt_dn", "Minneapolis", 39, NULL,
	  "ambient_red = 72 ambient_green = 72 ambient_blue = 72 ambient_mod_factor = 0.2 heading_0 = -30 pitch_0 = -60 red_0 = 110 green_0 = 110 blue_0 = 105 mod_factor_0 = 0.8 heading_1 = 200 pitch_1 = 33 red_1 = 23 green_1 = 24 blue_1 = 30 mod_factor_1 = 0.1 fog_red = 0 fog_green = 0 fog_blue = 0 fog_alpha = 0 fog_dist = 0" },
	{ "rt_mar", "Marseille", 43, NULL,
	  "ambient_red = 72 ambient_green = 72 ambient_blue = 72 ambient_mod_factor = 0.2 heading_0 = -30 pitch_0 = -60 red_0 = 110 green_0 = 110 blue_0 = 105 mod_factor_0 = 0.8 heading_1 = 200 pitch_1 = 33 red_1 = 23 green_1 = 24 blue_1 = 30 mod_factor_1 = 0.1 fog_red = 0 fog_green = 0 fog_blue = 0 fog_alpha = 0 fog_dist = 0" },
	{ "rt_nyc", "NY City", 44, NULL,
	  "ambient_red = 72 ambient_green = 72 ambient_blue = 72 ambient_mod_factor = 0.2 heading_0 = -30 pitch_0 = -60 red_0 = 110 green_0 = 110 blue_0 = 105 mod_factor_0 = 0.8 heading_1 = 200 pitch_1 = 33 red_1 = 23 green_1 = 24 blue_1 = 30 mod_factor_1 = 0.1 fog_red = 0 fog_green = 0 fog_blue = 0 fog_alpha = 0 fog_dist = 0" },
	{ "rt_skatestreet", "Skatestreet", 46, NULL,
	  "ambient_red = 72 ambient_green = 72 ambient_blue = 72 ambient_mod_factor = 0.2 heading_0 = -30 pitch_0 = -60 red_0 = 110 green_0 = 110 blue_0 = 105 mod_factor_0 = 0.8 heading_1 = 200 pitch_1 = 33 red_1 = 23 green_1 = 24 blue_1 = 30 mod_factor_1 = 0.1 fog_red = 0 fog_green = 0 fog_blue = 0 fog_alpha = 0 fog_dist = 0" },
	{ "rt_bullring", "The Bullring", 48, NULL,
	  "ambient_red = 72 ambient_green = 72 ambient_blue = 72 ambient_mod_factor = 0.2 heading_0 = -30 pitch_0 = -60 red_0 = 110 green_0 = 110 blue_0 = 105 mod_factor_0 = 0.8 heading_1 = 200 pitch_1 = 33 red_1 = 23 green_1 = 24 blue_1 = 30 mod_factor_1 = 0.1 fog_red = 0 fog_green = 0 fog_blue = 0 fog_alpha = 0 fog_dist = 0" },
	{ "rt_chopper", "Chopper Drop", 49, NULL,
	  "ambient_red = 72 ambient_green = 72 ambient_blue = 72 ambient_mod_factor = 0.2 heading_0 = -30 pitch_0 = -60 red_0 = 110 green_0 = 110 blue_0 = 105 mod_factor_0 = 0.8 heading_1 = 200 pitch_1 = 33 red_1 = 23 green_1 = 24 blue_1 = 30 mod_factor_1 = 0.1 fog_red = 0 fog_green = 0 fog_blue = 0 fog_alpha = 0 fog_dist = 0" },
	{ "rt_hvn", "Skate Heaven", 50, NULL,
	  "ambient_red = 72 ambient_green = 72 ambient_blue = 72 ambient_mod_factor = 0.2 heading_0 = -30 pitch_0 = -60 red_0 = 110 green_0 = 110 blue_0 = 105 mod_factor_0 = 0.8 heading_1 = 200 pitch_1 = 33 red_1 = 23 green_1 = 24 blue_1 = 30 mod_factor_1 = 0.1 fog_red = 0 fog_green = 0 fog_blue = 0 fog_alpha = 0 fog_dist = 0" },
	{ "rt_found", "The Foundry", 51, NULL,
	  "ambient_red = 72 ambient_green = 72 ambient_blue = 72 ambient_mod_factor = 0.2 heading_0 = -30 pitch_0 = -60 red_0 = 110 green_0 = 110 blue_0 = 105 mod_factor_0 = 0.8 heading_1 = 200 pitch_1 = 33 red_1 = 23 green_1 = 24 blue_1 = 30 mod_factor_1 = 0.1 fog_red = 0 fog_green = 0 fog_blue = 0 fog_alpha = 0 fog_dist = 0" },
	{ "rt_th3can", "Canada", 52, NULL,
	  "ambient_red = 72 ambient_green = 72 ambient_blue = 72 ambient_mod_factor = 0.2 heading_0 = -30 pitch_0 = -60 red_0 = 110 green_0 = 110 blue_0 = 105 mod_factor_0 = 0.8 heading_1 = 200 pitch_1 = 33 red_1 = 23 green_1 = 24 blue_1 = 30 mod_factor_1 = 0.1 fog_red = 0 fog_green = 0 fog_blue = 0 fog_alpha = 0 fog_dist = 0" },
	{ "rt_rio", "Rio", 53, NULL,
	  "ambient_red = 72 ambient_green = 72 ambient_blue = 72 ambient_mod_factor = 0.2 heading_0 = -30 pitch_0 = -60 red_0 = 110 green_0 = 110 blue_0 = 105 mod_factor_0 = 0.8 heading_1 = 200 pitch_1 = 33 red_1 = 23 green_1 = 24 blue_1 = 30 mod_factor_1 = 0.1 fog_red = 0 fog_green = 0 fog_blue = 0 fog_alpha = 0 fog_dist = 0" },
	{ "rt_sub", "Suburbia", 54, NULL,
	  "ambient_red = 72 ambient_green = 72 ambient_blue = 72 ambient_mod_factor = 0.2 heading_0 = -30 pitch_0 = -60 red_0 = 110 green_0 = 110 blue_0 = 105 mod_factor_0 = 0.8 heading_1 = 200 pitch_1 = 33 red_1 = 23 green_1 = 24 blue_1 = 30 mod_factor_1 = 0.1 fog_red = 0 fog_green = 0 fog_blue = 0 fog_alpha = 0 fog_dist = 0" },
	{ "rt_th3ap", "Airport", 55, NULL,
	  "ambient_red = 72 ambient_green = 72 ambient_blue = 72 ambient_mod_factor = 0.2 heading_0 = -30 pitch_0 = -60 red_0 = 110 green_0 = 110 blue_0 = 105 mod_factor_0 = 0.8 heading_1 = 200 pitch_1 = 33 red_1 = 23 green_1 = 24 blue_1 = 30 mod_factor_1 = 0.1 fog_red = 0 fog_green = 0 fog_blue = 0 fog_alpha = 0 fog_dist = 0" },
	{ "rt_si", "Skater Island", 56, NULL,
	  "ambient_red = 72 ambient_green = 72 ambient_blue = 72 ambient_mod_factor = 0.2 heading_0 = -30 pitch_0 = -60 red_0 = 110 green_0 = 110 blue_0 = 105 mod_factor_0 = 0.8 heading_1 = 200 pitch_1 = 33 red_1 = 23 green_1 = 24 blue_1 = 30 mod_factor_1 = 0.1 fog_red = 0 fog_green = 0 fog_blue = 0 fog_alpha = 0 fog_dist = 0" },
	{ "rt_la", "Los Angeles", 57, NULL,
	  "ambient_red = 72 ambient_green = 72 ambient_blue = 72 ambient_mod_factor = 0.2 heading_0 = -30 pitch_0 = -60 red_0 = 110 green_0 = 110 blue_0 = 105 mod_factor_0 = 0.8 heading_1 = 200 pitch_1 = 33 red_1 = 23 green_1 = 24 blue_1 = 30 mod_factor_1 = 0.1 fog_red = 0 fog_green = 0 fog_blue = 0 fog_alpha = 0 fog_dist = 0" },
	{ "rt_tok", "Tokyo", 58, NULL,
	  "ambient_red = 72 ambient_green = 72 ambient_blue = 72 ambient_mod_factor = 0.2 heading_0 = -30 pitch_0 = -60 red_0 = 110 green_0 = 110 blue_0 = 105 mod_factor_0 = 0.8 heading_1 = 200 pitch_1 = 33 red_1 = 23 green_1 = 24 blue_1 = 30 mod_factor_1 = 0.1 fog_red = 0 fog_green = 0 fog_blue = 0 fog_alpha = 0 fog_dist = 0" },
	{ "rt_crushp", "Cruise Ship", 59, NULL,
	  "ambient_red = 72 ambient_green = 72 ambient_blue = 72 ambient_mod_factor = 0.2 heading_0 = -30 pitch_0 = -60 red_0 = 110 green_0 = 110 blue_0 = 105 mod_factor_0 = 0.8 heading_1 = 200 pitch_1 = 33 red_1 = 23 green_1 = 24 blue_1 = 30 mod_factor_1 = 0.1 fog_red = 0 fog_green = 0 fog_blue = 0 fog_alpha = 0 fog_dist = 0" },
	{ "rt_th3oil", "Oil Rig", 60, NULL,
	  "ambient_red = 72 ambient_green = 72 ambient_blue = 72 ambient_mod_factor = 0.2 heading_0 = -30 pitch_0 = -60 red_0 = 110 green_0 = 110 blue_0 = 105 mod_factor_0 = 0.8 heading_1 = 200 pitch_1 = 33 red_1 = 23 green_1 = 24 blue_1 = 30 mod_factor_1 = 0.1 fog_red = 0 fog_green = 0 fog_blue = 0 fog_alpha = 0 fog_dist = 0" },
	// THPS1 Streets, San Francisco: ReTHAWed never remade it, converted from the
	// PS1 disc (desktop/tools/thps1_level_to_thug.py). Its own PS1 vertex
	// lighting, so the lights only reach the skater.
	{ "rt_th1sf", "San Francisco (THPS)", 61, NULL,
	  "ambient_red = 72 ambient_green = 72 ambient_blue = 72 ambient_mod_factor = 0.2 heading_0 = -30 pitch_0 = -60 red_0 = 110 green_0 = 110 blue_0 = 105 mod_factor_0 = 0.8 heading_1 = 200 pitch_1 = 33 red_1 = 23 green_1 = 24 blue_1 = 30 mod_factor_1 = 0.1 fog_red = 0 fog_green = 0 fog_blue = 0 fog_alpha = 0 fog_dist = 0" },
};

static bool niveau_installe( const char *dossier )
{
	char vita[256], chemin[1024];
	snprintf( vita, sizeof( vita ), "ux0:data/thug/Data/levels/%s/%s.scn.xbx", dossier, dossier );
	desktop_host_path( vita, chemin, sizeof( chemin ));
	FILE *f = fopen( chemin, "rb" );
	if( f ) fclose( f );
	return f != NULL;
}


// Loading screen of each converted level (Marcus 2026-11-28): THUG ships
// THPS4's own; the THPS1-3 ones are images/loadscrn_rt_<zone> from the
// loading-screens zip. School and Downhill Jam have none yet.
static const char *ecran_chargement( const char *dossier )
{
	static const struct { const char *dossier, *ecran; } t[] = {
		{ "Sch", "loadscrn_col" }, { "SF2", "loadscrn_sanfran" }, { "Alc", "loadscrn_alcatraz" },
		{ "Kon", "loadscrn_Kona" }, { "Jnk", "loadscrn_shipyard" }, { "Lon", "loadscrn_london" },
		{ "Zoo", "loadscrn_Zoo" }, { "Cnv", "loadscrn_Carnival" }, { "Hof", "loadscrn_chicago" },
		{ "rt_ware", "loadscrn_rt_ware" }, { "rt_burn", "loadscrn_rt_burn" }, { "rt_ros", "loadscrn_rt_ros" } };
	for( size_t i = 0; i < sizeof( t ) / sizeof( t[0] ); ++i )
		if( !strcmp( t[i].dossier, dossier )) return t[i].ecran;
	return "loadscrn_generic";
}

static std::string struct_niveau( const NiveauTH4 &n )
{
	char t[4096], ciel[128], depart[128];
	ciel[0] = depart[0] = 0;
	if( n.startup )
	{
		snprintf( ciel, sizeof( ciel ), "sky = \"%s_Sky\"\n", n.dossier );
		snprintf( depart, sizeof( depart ), "startup_script = %s\n", n.startup );
	}
	else	// ReTHAWed zone: its own <zone>_setup, renamed <L>_setup by the converter
	{
		snprintf( depart, sizeof( depart ), "setup_script = %s_setup\n", n.dossier );
		// and ReTHAWed's sky, when the converter wrote one (THAW_SKIES)
		char s[128];
		snprintf( s, sizeof( s ), "%s_Sky", n.dossier );
		if( niveau_installe( s )) snprintf( ciel, sizeof( ciel ), "sky = \"%s\"\n", s );
	}
	snprintf( t, sizeof( t ),
		"Level_TH4_%s = {\n"
		"structure_name = Level_TH4_%s\n"
		"load_script = Load_TH4_%s\n"
		"name = \"%s\"\n"
		"loading_screen = \"%s\"\n"
		"loading_time = 9\n"
		"pre = \"NJ.pre\"\n"
		"level = \"%s\"\n"
		"%s"
		"qb = \"levels\\%s\\%s.qb\"\n"
		"level_qb = \"levels\\%s\\%s_scripts.qb\"\n"
		"default_stats = 5\n"
		"level_number = %d\n"
		"%s"
		"goals_script = TH4_Goals_%s\n"
		"%s\n"
		"}\n"
		"script Load_TH4_%s\n"
		"load_level Level_TH4_%s\n"
		"endscript\n"
		// THPS4's own <L>_Goals, once the converter has added the AddGoal_
		// wrappers it needs (older conversions don't have them).
		"script TH4_Goals_%s\n"
		"if ScriptExists AddGoal_Skate\n"
		"if ScriptExists %s_Goals\n"
		"%s_Goals\n"
		"endif\n"
		"endif\n"
		"endscript\n",
		n.dossier, n.dossier, n.dossier, n.nom, ecran_chargement( n.dossier ), n.dossier, ciel, n.dossier, n.dossier, n.dossier, n.dossier,
		n.numero, depart, n.dossier, n.lumieres, n.dossier, n.dossier, n.dossier, n.dossier, n.dossier );
	return t;
}

static std::string choix_niveau( const NiveauTH4 &n )
{
	char t[512];
	snprintf( t, sizeof( t ),
		"{ text = \"%s\" level_num = %d points_to_unlock = 0 num_am_goals = 0 num_goals = 0 flag = LEVEL_UNLOCKED_NJ level = load_TH4_%s%s }\n",
		n.nom, n.numero, n.dossier, n.startup ? "" : " desktop_rt = 1" );
	return t;
}

static void patch_niveaux( const unsigned char *qb, const std::vector<Jeton> &j, std::vector<Modif> &m )
{
	// levels.qb: the one with 'script load_level'
	const uint32_t n_load = crc( "load_level" ), n_info = crc( "level_select_menu_level_info" );
	for( size_t k = 0; k + 1 < j.size(); ++k )
		if( qb[j[k].pos] == T_SCRIPT && est_nom( qb, j[k + 1], n_load ))
		{
			Ecrit w; w.eol();
			for( const NiveauTH4 &n : s_niveaux_th4 )
				if( niveau_installe( n.dossier ))
				{
					compile_q( w, struct_niveau( n ).c_str());
					VLOG( "MUS", "levels: THPS4 %s added", n.nom );
				}
			m.push_back( Modif{ j.back().pos, 0, w.o } );
			break;
		}
	// gamemenu.qb: level_select_menu_level_info = [ ... ]
	for( size_t k = 0; k + 2 < j.size(); ++k )
	{
		if( !est_nom( qb, j[k], n_info ) || qb[j[k + 1].pos] != T_EGAL ) continue;
		size_t a = sans_eol( qb, j, k + 2 );
		if( a >= j.size() || qb[j[a].pos] != T_TAB ) continue;
		// Before the Created Park entry (the struct holding level = load_sk5ed_gameplay),
		// else at the end.
		const uint32_t n_level = crc( "level" ), n_parc = crc( "load_sk5ed_gameplay" );
		int n = 0;
		size_t entree = 0, ou = 0;
		for( ; a < j.size(); ++a )
		{
			const unsigned char c = qb[j[a].pos];
			if( c == T_TAB || c == T_STRUCT )
			{
				if( n == 1 && c == T_STRUCT ) entree = a;
				++n;
			}
			else if(( c == T_FTAB || c == T_FSTRUCT ) && --n == 0 ) break;
			else if( !ou && n == 2 && a + 2 < j.size() && est_nom( qb, j[a], n_level ) && qb[j[a + 1].pos] == T_EGAL && est_nom( qb, j[a + 2], n_parc ))
				ou = entree;
		}
		if( a >= j.size()) return;
		if( !ou ) ou = a;
		Ecrit w;
		for( const NiveauTH4 &l : s_niveaux_th4 )
			if( niveau_installe( l.dossier ))
				compile_q( w, choix_niveau( l ).c_str());
		m.push_back( Modif{ j[ou].pos, 0, w.o } );
		VLOG( "MUS", "level select: THPS4 levels added" );
		return;
	}
}

// Extra deck graphics (extra_decks.inc): appended to decks.qb's
// deck_graphic list when their texture is installed. Saves keep the deck by
// its desc_id (desktop_deck_<key>), so the list may grow without breaking them.
struct DeckExtra { const char *cle, *nom; };
static const DeckExtra s_decks_extra[] = {
#include "extra_decks.inc"
};

static void patch_decks( const unsigned char *qb, const std::vector<Jeton> &j, std::vector<Modif> &m )
{
	const uint32_t n = crc( "deck_graphic" );
	for( size_t k = 0; k + 2 < j.size(); ++k )
	{
		if( !est_nom( qb, j[k], n ) || qb[j[k + 1].pos] != T_EGAL ) continue;
		size_t a = sans_eol( qb, j, k + 2 );
		if( a >= j.size() || qb[j[a].pos] != T_TAB ) continue;
		int niveau = 0;
		for( ; a < j.size(); ++a )
		{
			const unsigned char c = qb[j[a].pos];
			if( c == T_TAB || c == T_STRUCT ) ++niveau;
			else if(( c == T_FTAB || c == T_FSTRUCT ) && --niveau == 0 ) break;
		}
		if( a >= j.size() || qb[j[a].pos] != T_FTAB ) return;
		std::string t;
		int nb = 0;
		for( size_t i = 0; i < sizeof( s_decks_extra ) / sizeof( s_decks_extra[0] ); ++i )
		{
			char vita[256], chemin[1024];
			snprintf( vita, sizeof( vita ), "ux0:data/thug/Data/textures/boards/desktop/%s.img.xbx", s_decks_extra[i].cle );
			desktop_host_path( vita, chemin, sizeof( chemin ));
			FILE *f = fopen( chemin, "rb" );
			if( !f ) continue;
			fclose( f );
			char e[512];
			snprintf( e, sizeof( e ), "{ desc_id = desktop_deck_%s frontend_desc = \"%s\" common_deck_graphic_params with = \"textures/boards/desktop/%s\" }\n",
			          s_decks_extra[i].cle, s_decks_extra[i].nom, s_decks_extra[i].cle );
			t += e;
			++nb;
		}
		if( !nb ) return;
		Ecrit w; compile_q( w, t.c_str());
		m.push_back( Modif{ j[a].pos, 0, w.o } );
		VLOG( "MUS", "decks: %d extra deck graphics added", nb );
		return;
	}
}

extern "C" unsigned char *custom_music_patch_qb( const char *file_name, const unsigned char *qb )
{
	if( !qb ) return NULL;
	scanne();
	std::vector<Jeton> j;
	if( !decoupe( qb, j ))
	{
		VLOG( "MUS", "custom music: could not read %s", file_name ? file_name : "?" );
		return NULL;
	}
	std::vector<Modif> m;
	if( !s_pistes.empty()) patch_liste( qb, j, m );
	patch_soundtrack( qb, j, m );
	patch_player_model( qb, j, m );
	patch_niveaux( qb, j, m );
	patch_air_shuffle( qb, j, m );
	patch_boostplant( qb, j, m );
	patch_debut( qb, j, m, "Trick_WallPlant", "ClearTrickQueue\n" );
	patch_debut( qb, j, m, "DoPerfectCheck", "if DesktopClassicRules\nreturn\nendif\n" );	// Pro Skater 1-3: no perfect / sloppy landings
	patch_avant( qb, j, m, "goal_add_ped_arrow", "FormatText", "DesktopDmMarker goal_id = <goal_id>\n" );	// Demented goal markers
	patch_quitter( qb, j, m );
	patch_sans_mtx( qb, j, m );
	patch_controls( qb, j, m );
	patch_portraits_menu( qb, j, m );
	patch_portraits_select( qb, j, m );
	patch_pause_extras( qb, j, m );
	patch_pause_live( qb, j, m );
	// Pro Skater 3 career (desktop_th3_glue.cpp): THPS3's pause menu and,
	// once a run is over, its end-of-run menu instead of THUG's Single
	// Session items (desktop_th3_pause_items). The end-of-run menu has no
	// way back to the level but a new run (no_exit: Back does nothing).
	patch_avant( qb, j, m, "create_pause_menu", "kill_start_key_binding",
		"if DesktopTH3InCareer\n"
		"if DesktopTH3Run over\n"
		"if NOT GotParam no_exit\n"
		"create_pause_menu no_exit\n"
		"return\n"
		"endif\n"
		"endif\n"
		"kill_start_key_binding\n"
		"add_music_track_text pos = (900,320)\n"
		"desktop_th3_pause_items <...>\n"
		"kill_blur start = 0\n"
		"build_pause_menu_parts show_deck = show_deck\n"
		"return\n"
		"endif\n" );
	// ...the high scores after a run lead there, never back to the level
	patch_avant( qb, j, m, "high_scores_menu_exit", "GoalManager_ShowPoints",
		"if DesktopTH3Run over\n"
		"RemoveParameter restart_node\n"
		"endif\n" );
	// ...and a run's end always shows them (a dialog box up at that moment
	// would send the skater back to the start, the clock stopped)
	patch_debut( qb, j, m, "goal_trickattack_deactivate",
		"if DesktopTH3InCareer\n"
		"if NOT GotParam quick_start\n"
		"if ObjectExists id = dialog_bg_anchor\n"
		"dialog_box_exit\n"
		"endif\n"
		"endif\n"
		"endif\n" );
	// Edit Tricks and Sound Options come back to that pause menu
	patch_debut( qb, j, m, "edit_tricks_menu_exit",
		"if DesktopTH3InCareer\n"
		"if NOT GotParam just_remove\n"
		"restore_start_key_binding\n"
		"create_pause_menu\n"
		"return\n"
		"endif\n"
		"endif\n" );
	patch_debut( qb, j, m, "sound_options_exit",
		"if DesktopTH3InCareer\n"
		"if NOT GotParam just_remove\n"
		"sound_options_exit just_remove\n"
		"create_pause_menu\n"
		"return\n"
		"endif\n"
		"endif\n" );
	patch_debut( qb, j, m, "cleanup_before_loading_level", "DesktopTH3Run unload\n" );
	// Quit, "No", from the end-of-run menu: back to it, not to the level
	patch_debut( qb, j, m, "quit_game_dialog_box_exit",
		"if DesktopTH3Run over\n"
		"generic_menu_pad_back_sound\n"
		"dialog_box_exit anchor_id = quit_dialog_anchor\n"
		"create_pause_menu no_exit\n"
		"return\n"
		"endif\n" );
	// a goal retry (Select) is the career's Retry; none from the end of a run
	patch_debut( qb, j, m, "RetryCurrentGoal",
		"if DesktopTH3InCareer\n"
		"if NOT DesktopTH3Run over\n"
		"DesktopTH3Run retry\n"
		"endif\n"
		"return\n"
		"endif\n" );
	patch_view_tricks( qb, j, m );
	wrap_lignes( qb, j, m, "create_edit_tricks_menu", "PauseMusicAndStreams", NULL );
	wrap_lignes( qb, j, m, "goal_fail", "create_speech_box", NULL );	// "Press START to retry goal"
	// Demented: the music plays on in the pause menu (the game doesn't
	// freeze either), and no cheats in Options
	wrap_lignes( qb, j, m, "create_pause_menu", "PauseMusicAndStreams", NULL );
	wrap_lignes( qb, j, m, "create_options_menu", "make_theme_menu_item", "menu_real_cheats" );
	wrap_lignes( qb, j, m, "create_options_menu", "make_theme_menu_item", "menu_cheats" );
	// Demented (Marcus): no Watch Cutscenes or Game Progress, and the sound
	// options leave the music playing
	wrap_lignes( qb, j, m, "create_options_menu", "make_theme_menu_item", "menu_watch_cutscenes" );
	wrap_lignes( qb, j, m, "create_options_menu", "make_theme_menu_item", "menu_game_progress" );
	{
		static const char *son[] = { "create_sound_options_menu", "sound_options_exit", "focus_skip_track", "unfocus_skip_track",
			"menu_music_level_focus", "menu_music_level_unfocus", "menu_music_special_focus", "menu_music_special_unfocus",
			"skip_track_focus", "skip_track_unfocus", "playlist_menu_unfocus" };
		for( size_t i = 0; i < sizeof( son ) / sizeof( son[0] ); ++i ) wrap_lignes( qb, j, m, son[i], "PauseMusic", NULL );
	}
	patch_histoire( qb, j, m );
	patch_dm_goals( qb, j, m );
	// View Goals (Marcus 2026-11-14): opens at the level's first chapter, then
	// at the one last picked until the level changes (DesktopViewGoalsChapter)
	patch_avant( qb, j, m, "create_chapter_menu", "hide_current_goal",
		"if NOT GotParam select_team\n"
		"DesktopViewGoalsChapter story = <currentChapter>\n"
		"change current_chapter = <desktop_chapter>\n"
		"endif\n" );
	patch_debut( qb, j, m, "chapter_menu_exit", "DesktopViewGoalsRemember\n" );
	// Pro Skater 4 career: THPS4's own goal list (the level's goals, locked ones
	// greyed), not THUG's chapters
	patch_debut( qb, j, m, "create_chapter_menu", "if DesktopTH4Active\nif NOT GotParam select_team\ncreate_view_goals_menu\nreturn\nendif\nendif\n" );
	{
		static const char *chef[] = { "NY_AddGoal_Boneless01", "NY_AddGoal_Boneless02", "NY_AddGoal_Boneless03",
			"NY_Goal_NoComply_Counter", "NY_Goal_Boneless02_TrickChecker", "NY_Goal_Boneless03_TrickChecker" };
		for( size_t i = 0; i < sizeof( chef ) / sizeof( chef[0] ); ++i ) patch_jump( qb, j, m, chef[i] );
	}
	// Use the existing save selection with the desktop filesystem-backed card.
	patch_debut( qb, j, m, "maybe_auto_load_from_memory_card",
		"if DesktopFirstSaveCheck\n"
		"change DoAutoload = 0\n"
		"SpawnScript wait_and_pause_skater params = { time = 1 }\n"
		"CheckForCardOnBootup\n"
		"return\nendif\nchange DoAutoload = 0\n" );
	patch_debut(qb, j, m, "create_main_menu", "change attempted_xbox_autoload = 1\n");
	patch_debut(qb, j, m, "xbox_autoload_message",
		"change attempted_xbox_autoload = 1\nlaunch_main_menu\nreturn\n");
	patch_debut( qb, j, m, "career_autoload_launch_current_level",
		"change show_career_startup_menu = 1\n" );
	patch_debut( qb, j, m, "mcmess_CheckingCard",
		"create_dialog_box_with_wait { title = \"Checking ...\" text_dims = (256.0, 0.0)\n"
		"text = \"Checking memory card (8MB) (for PlayStation 2) in MEMORY CARD slot 1. Do not remove memory card (8MB) (for PlayStation 2), controller, or reset/switch off the console.\"\n"
		"add_loading_anim = add_loading_anim no_bg = <no_bg> }\nreturn\n" );
	patch_debut( qb, j, m, "mcmess_LoadingData",
		"create_dialog_box_with_wait { title = \"Loading ...\" text_dims = (256.0, 0.0)\n"
		"text = \"Loading data. Do not remove memory card (8MB) (for PlayStation 2), controller, or reset/switch off the console.\"\n"
		"add_loading_anim = add_loading_anim }\nno_animate = <no_animate>\nreturn\n" );
	// THUG Zero: armed by its story menu item, disarmed by any other way out.
	// flips/rolls landed before they come round bail (trickcomponent.cpp)
	patch_debut( qb, j, m, "Land", "if DesktopAirFlipBail\nGoto DoingTrickBail\nendif\n" );
	// THUG2: flips and rolls only while a flip or grab trick is going
	patch_debut( qb, j, m, "FlipTrick", "DesktopAirTrickMark\n" );
	patch_debut( qb, j, m, "HoldAbleFlipTrick", "DesktopAirTrickMark\n" );
	patch_debut( qb, j, m, "GrabTrick", "DesktopAirTrickMark\n" );
	patch_debut( qb, j, m, "create_career_options_menu", "DesktopZeroArm off\n" );
	patch_debut( qb, j, m, "cancel_new_career", "DesktopZeroArm off\n" );
	// Difficulty menu: Twisted (THUG Zero) and Demented after Sick.
	patch_difficultes( qb, j, m );
	patch_debut( qb, j, m, "set_career_difficulty",
		"if NOT GotParam from_ss_menu\n"
		"if GotParam desktop_twisted\n"
		"DesktopZeroArm on\n"
		"endif\n"
		"if DesktopZeroArmed\n"
		"<dif> = 2\n"
		"SetGlobalFlag flag = 511\n"
		"else\n"
		"UnSetGlobalFlag flag = 511\n"
		"endif\n"
		"DesktopZeroArm off\n"
		"if GotParam desktop_demented\n"
		"DesktopDementedStart\n"
		"else\n"
		"DesktopDementedStop\n"
		"endif\n"
		"endif\n" );
	// Demented: dealt a skater instead of the create-a-skater, no saving,
	// missing goal tricks slotted in, a life per chapter, its own ending.
	patch_debut( qb, j, m, "goal_check_for_required_tricks",
		"if DesktopDemented\n"
		"GoalManager_GetGoalParams name = <goal_id>\n"
		"if GotParam required_tricks\n"
		"DesktopDementedSlotTricks required_tricks = <required_tricks>\n"
		"endif\n"
		"endif\n" );
	patch_debut( qb, j, m, "goal_want_to_save",
		"if DesktopDemented\n"
		"SpawnScript desktop_demented_nosave\n"
		"return\n"
		"endif\n" );
	patch_debut( qb, j, m, "launch_pause_menu_save_game_sequence", "if DesktopDemented\nreturn\nendif\n" );
	// no goal retries in Demented (pause menu items are hidden; this also
	// covers retry-on-Select)
	patch_debut( qb, j, m, "RetryCurrentGoal", "if DesktopDemented\nreturn\nendif\n" );
	// one goal at a time in Demented: no new goal offers while one runs
	patch_debut( qb, j, m, "goal_got_trigger", "if DesktopDemented\nif GoalManager_HasActiveGoals\nreturn\nendif\nendif\n" );
	// chapter 26 in Demented (Marcus): only the pro challenge dealt up now is
	// offered, in the chapter menu and by its pro
	patch_debut( qb, j, m, "goal_got_trigger", "if DesktopDementedHidesGoal goal_id = <goal_id>\nreturn\nendif\n" );
	patch_debut( qb, j, m, "chapter_goal_add_item", "if DesktopDementedHidesGoal <...>\nreturn\nendif\n" );
	// the Big Apple / San Diego / Moscow filmers stand with the photographer's
	// anims (Photographer_goal_wait) but their levels only load the video
	// guy's: they T-posed. The video set brings the photo set along.
	patch_debut( qb, j, m, "animload_Ped_Video", "animload_Ped_Photo LoadFunction = <LoadFunction>\n" );
	// ...but NY has no photo anims in any .pre (only SD/HI do), so Manhattan's
	// filmers still T-posed: a ped told to stand with photo anims it hasn't
	// got uses the video guy's set (Video_goal_wait) when it has that.
	patch_debut( qb, j, m, "Ped_InitAI",
		"if GotParam standing_anims\n"
		"if NOT AnimExists Ped_Photo_CheckCamera\n"
		"if AnimExists Ped_Video_CheckCamera\n"
		"standing_anims = Video_goal_wait\n"
		"endif\nendif\nendif\n" );
	// Demented (Marcus): no Set Restart / Goto Cust Restart in the pause options,
	// and coming back from Watch Cutscenes doesn't freeze the game
	patch_debut( qb, j, m, "create_options_menu", "if DesktopDemented\nNoCustomRestarts = 1\nendif\n" );
	patch_debut( qb, j, m, "script_change_tod", "DesktopRandoTod\nDesktopDayNightOverride\n" );	// Demented Random World; live day/night
	patch_debut( qb, j, m, "watch_cutscene_done", "if DesktopDemented\nDebounce X 0.5\npause_menu_gradient on\ncreate_watch_cutscenes_menu\nreturn\nendif\n" );
	// Edit Skater BEFORE the first cutscene in every story mode (Marcus
	// 2026-11-14; Demented created-skater runs too since 2026-11-18): the
	// pre-CAS menu first, then the Demented deal, then Intro_01, then Intro_02.
	// Not with Chaos/Random World (Marcus, later the same day): the skater is
	// a random deal there, so no Edit Skater: dealt, Intro_01, Intro_02.
	patch_debut( qb, j, m, "play_first_cutscene",
		"if NOT DesktopDementedRandomSkater\n"
		"launch_pre_cas_menu wait_for_skater = wait_for_skater\n"
		"return\n"
		"endif\n"
		"if DesktopDementedNeedsDeal\n"
		"desktop_demented_roll\n"
		"endif\n" );
	patch_debut( qb, j, m, "launch_pre_cas_menu",
		"if DesktopDementedRandomSkater\n"
		"if DesktopDementedNeedsDialog\n"
		"if NOT ( goto_cad = 1 )\n"
		"desktop_demented_deal\n"
		"return\n"
		"endif\n"
		"endif\n"
		"endif\n" );
	patch_debut( qb, j, m, "show_intro_2",
		"if NOT DesktopDementedRandomSkater\n"
		"if DesktopDementedNeedsDeal\n"
		"desktop_demented_roll\n"
		"endif\n"
		"DesktopDementedDialogShown\n"
		"killskatercamanim all\n"
		"unpausegame\n"
		"PlayCutscene name = \"cutscenes\\Intro_01.cut\" exitScript = desktop_intro_2 dont_unload_anims\n"
		"return\n"
		"endif\n" );
	// Demented's first Edit Skater menu (before the deal): everything
	// unlocked, boards included, and Design Deck open (Marcus 2026-11-18)
	patch_debut( qb, j, m, "create_pre_cas_menu", "DesktopDementedUnlockAll\n" );
	patch_debut( qb, j, m, "cas_item_is_visible",
		"if DesktopDementedUnlockAll\n"
		"RemoveParameter unlock_flag\n"
		"RemoveParameter only_if_unlocked\n"
		"endif\n" );
	// View Tricks (Demented) goes back to the pause menu
	patch_debut( qb, j, m, "edit_tricks_menu_exit",
		"if DesktopDemented\n"
		"if NOT GotParam just_remove\n"
		"if NOT LevelIs load_skateshop\n"
		"restore_start_key_binding\n"
		"create_pause_menu\n"
		"return\n"
		"endif\n"
		"endif\n"
		"endif\n" );
	patch_debut( qb, j, m, "launch_options_menu_save_game_sequence", "if DesktopDemented\nreturn\nendif\n" );
	// Demented (Marcus): no Create-A-Trick menu after the CAT goals (Nut
	// Buster, Soul Skating): "Return to Game" is taken for you.
	patch_debut( qb, j, m, "goal_cat_create_menu",
		"if DesktopDemented\n"
		"GoalManager_GetGoalParams name = <goal_id>\n"
		"if ( <should_create_cat_menu> = 1 )\n"
		"goal_cat_refuse_cat_menu goal_id = <goal_id>\n"
		"endif\n"
		"return\n"
		"endif\n" );
	// ...no Peralta skateshop visit: straight back to New York, as leaving
	// the shop would (the shop still gets unlocked)...
	patch_debut( qb, j, m, "NY03_SkateshopUnlocked",
		"if DesktopDemented\n"
		"SetGlobalFlag flag = BOARDSHOP_UNLOCKED\n"
		"change in_ny03_sequence = 0\n"
		"change_level level = load_ny next_level_script = NY03_back_from_boardshop\n"
		"return\n"
		"endif\n" );
	// ...and no Create-A-Deck before Vancouver.
	patch_debut( qb, j, m, "change_level_to_cad",
		"if DesktopDemented\n"
		"if ( in_cad_cutscene_sequence = 1 )\n"
		"cad_exit_to_vc\n"
		"return\n"
		"endif\n"
		"endif\n" );
	patch_debut( qb, j, m, "ShownChapterTitle_Spawned",
		"GoalManager_GetCurrentChapterAndStage\n"
		"DesktopDementedChapter chapter = <currentchapter>\n" );
	patch_debut( qb, j, m, "HI_Endgame_show_messages_spawned",
		"if DesktopDemented\n"
		"pausegame\n"
		"StopStream\n"
		"PlayStream FoundAllGaps vol = 150\n"
		"DesktopDementedWon\n"
		"create_dialog_box { title = \"RUN COMPLETE\" title_font = testtitle text = <text> pos = (320,240) just = [ center center ] "
		"text_rgba = [ 88 105 112 128 ] text_dims = (330,0) line_spacing = 0.85 "
		"buttons = [ { font = small text = \"OK\" pad_choose_script = desktop_demented_quit } ] delay_input }\n"
		"return\n"
		"endif\n" );
	patch_pietons( qb, j, m );
	patch_decks( qb, j, m );
	patch_gta_corps( qb, j, m );
	patch_voix( qb, j, m );
	patch_xbox( qb, j, m );
	patch_debut( qb, j, m, "select_skater_menu_add_hmenu_items", s_debut_secrets );
	// Pro Skater 4 career (desktop_th4_glue.cpp): the level select lists only
	// the THPS4 levels, each open once its flag is set; THUG's story doesn't
	// list them. Saving writes the PS4 career's own file, never a story save.
	patch_debut( qb, j, m, "level_select_menu_add_item",
		// ReTHAWed's THPS1-3 levels: free skate only for now
		// Pro Skater 3 career: only its nine levels, open by THPS3's rules,
		// each with this skater's goals or medal
		"if DesktopTH3Career picking\n"
		"if DesktopTH3Level level = <level>\n"
		"<flag> = <th3_flag>\n"
		"<text> = <th3_text>\n"
		"else\n"
		"return\n"
		"endif\n"
		"else\n"
		"if GotParam desktop_rt\n"
		"if GameModeEquals is_career\n"
		"return\n"
		"endif\n"
		"if DesktopTH4Active\n"
		"return\n"
		"endif\n"
		"endif\n"
		"if DesktopTH4Level level = <level>\n"
		"if DesktopTH4Active\n"
		"<flag> = <th4_flag>\n"
		// for sale: its price after the name; affordable = choosable
		"if GotParam th4_cost\n"
		"<desktop_th4_name> = <text>\n"
		"FormatText TextName = text \"%s (%c)\" s = <text> c = <th4_cost>\n"
		"if GotParam th4_buy\n"
		"<flag> = <th4_buy>\n"
		"<desktop_th4_buy> = 1\n"
		"endif\n"
		"endif\n"
		"else\n"
		"if GameModeEquals is_career\n"
		"return\n"
		"endif\n"
		"endif\n"
		"else\n"
		"if DesktopTH4Active\n"
		"return\n"
		"endif\n"
		"endif\n"
		"endif\n" );
	// PS4 career saves are real game saves (Marcus 2026-11-30): the pause
	// Save Game and the after-goal save go to the files menu as type
	// PS4Career (mcfuncs.cpp, desktop_th4_glue.cpp)
	patch_debut( qb, j, m, "launch_pause_menu_save_game_sequence",
		"if DesktopTH4Active\n"
		"destroy_pause_menu\n"
		"Change RetryScript = retry_launch_pause_menu_save_game_sequence\n"
		"Change AbortScript = back_to_pause_menu\n"
		"Change DoneScript = back_to_pause_menu\n"
		"Change SavingOrLoading = Saving\n"
		"check_card FileType = PS4Career Save\n"
		"launch_files_menu Save FileType = PS4Career\n"
		"return\n"
		"endif\n" );
	patch_debut( qb, j, m, "launch_beat_goal_save_game_sequence",
		"if DesktopTH4Active\n"
		"Change RetryScript = retry_launch_beat_goal_save_game_sequence\n"
		"Change AbortScript = back_to_beat_goal\n"
		"Change DoneScript = back_to_beat_goal\n"
		"Change SavingOrLoading = Saving\n"
		"check_card FileType = PS4Career Save\n"
		"launch_files_menu Save FileType = PS4Career\n"
		"return\n"
		"endif\n" );
	// the files menu: name, icon, info line, default file name
	patch_case( qb, j, m, "GetFileTypeName", "OptionsAndPros",
		"case PS4Career\n"
		"return filetype_name = \"PRO SKATER 4 CAREER\"\n" );
	patch_case( qb, j, m, "files_menu_add_item", "OptionsAndPros",
		"case PS4Career\n"
		"<file_type_icon> = mem_career\n" );
	patch_case( qb, j, m, "files_menu_focus", "OptionsAndPros",
		"case PS4Career\n"
		"FormatText textname = files_menu_file_info_text \"\\c3PRO SKATER 4: %n careers, best %p pro points\" n = <th4_careers> p = <th4_best>\n" );
	patch_case( qb, j, m, "CreateNew", "OptionsAndPros",
		"case PS4Career\n"
		"GetCustomSkaterName\n"
		"<filename> = <display_name>\n" );
	// no PS4 saves: "No Pro Skater 4 career saves...", not "No THUG PS4..." (Marcus)
	patch_avant( qb, j, m, "mcmess_NoFiles", "GetPlatform",
		"if ( <MenuFileType> = PS4Career )\n"
		"memcard_menus_cleanup\n"
		"create_error_box { title = \"No Saves\" text = \"No Pro Skater 4 career saves present on memory card (8MB) (for PlayStation 2) in MEMORY CARD slot 1.\" "
		"pad_back_script = reload_anims_then_run_abort_script buttons = [ { font = small text = \"Quit\" pad_choose_script = reload_anims_then_run_abort_script } ] }\n"
		"return\n"
		"endif\n" );
	// at boot the newest PS4 Career save loads with the story one
	patch_avant( qb, j, m, "auto_load", "GetMostRecentSave",
		"GetMostRecentSave <DirectoryListing> PS4Career\n"
		"if GotParam MostRecentSave\n"
		"desktop_th4_autoload <MostRecentSave>\n"
		"endif\n" );
	// College intro, PS4 career only (Marcus 2026-11-30: skater T-posed, no
	// photo guy, no text). THPS4's version waits on things this port lacks:
	// FreezeSkater plays StandIdle (no such skater anim in THUG: T-pose),
	// sch_intro_text lives in THPS4's goal_descriptions.qb (never loaded),
	// and its Obj_WaitAnimFinished / Obj_WaitMove waits never end when an
	// anim or the walk doesn't play. This one only waits on time: the photo
	// guy walks his path for 3 s, then talks with THPS4's line. The 25 s
	// guard stays as a last resort. No CAM_INTRO: THPS4's cam anim plays far
	// above College here (Marcus), so the normal skater camera stays.
	patch_debut( qb, j, m, "SCH_Ped_ExplainsGoals",
		"if DesktopTH4Active\n"
		"if NOT GameModeEquals is_career\n"
		"Die\n"
		"endif\n"
		"GoalManager_GetNumberOfGoalPoints total\n"
		"if NOT ( <goal_points> = 0 )\n"
		"Die\n"
		"endif\n"
		"exit_pause_menu\n"
		"kill_start_key_binding\n"
		"wait 1 gameframe\n"
		"SetGlobalFlag flag = GOALS_EXPLAINED\n"
		"SpawnScript desktop_th4_intro_guard\n"
		"Makeskatergoto desktop_th4_freeze\n"
		"Obj_SetPathAcceleration 20 mphps\n"
		"Obj_SetPathDeceleration 20 mphps\n"
		"Obj_SetPathVelocity 6 mph\n"
		"Obj_StickToGround distAbove = 3 distBelow = 6\n"
		"Obj_PlayAnim Anim = Ped_M_Walk1 Cycle\n"
		"Obj_FollowPathLinked\n"
		"wait 3 seconds\n"
		"Obj_PlayAnim Anim = Ped_M_Talk1 Cycle\n"
		"Obj_PlayStream photoguy_sch_goal_intro vol = 150 dropoff = 400 use_pos_info = 0\n"
		"KillSpawnedScript name = desktop_th4_intro_guard\n"
		"create_speech_box { text = \"Hey, if you want to open up some new places to skate, try talking to some of the guys with the arrows over their heads.\\nPress \\m0 to continue\" pad_choose_script = SCH_Ped_ExplainsGoalsDone }\n"
		"return\n"
		"endif\n" );
	// Pro Skater 4 career: skater select (desktop_th4_pick), its pro points,
	// its own skateshop menu, back to the PS4 career options
	patch_debut( qb, j, m, "select_skater_menu_back",
		"if DesktopTH3Career picking\n"
		"DesktopTH3Career unpick\n"
		"<callback> = desktop_th3_options\n"
		"endif\n"
		"if DesktopTH4Career picking\n"
		"DesktopTH4Career unpick\n"
		"<callback> = desktop_th4_options\n"
		"if ScreenElementExists id = desktop_th4_pp\n"
		"DestroyScreenElement id = desktop_th4_pp\n"
		"endif\n"
		"endif\n" );
	patch_avant( qb, j, m, "select_skater_hmenu_choose", "StopStream",
		"if DesktopTH4Career picking\n"
		"StopStream\n"
		"skater : Obj_MoveToNode name = trg_playerrestart Orient NoReset\n"
		"skater : CancelRotateDisplay\n"
		"skater : reset_model_lights\n"
		"skater : Obj_SpawnScript SkateshopGO\n"
		"launch_ss_menu\n"
		"skater : SetTags stopskateshopstreams = 1\n"
		"return\n"
		"endif\n" );
	patch_debut( qb, j, m, "create_ss_menu",
		"if DesktopTH4Career picking\n"
		"desktop_th4_ss_menu <...>\n"
		"return\n"
		"endif\n" );
	patch_avant( qb, j, m, "select_skater_hmenu_focus", "AssignAlias",
		"if DesktopTH4Career picking\n"
		"DesktopTH4Career points\n"
		"FormatText TextName = desktop_pp \"PRO POINTS: %p\" p = <th4_points>\n"
		"if ScreenElementExists id = desktop_th4_pp\n"
		"SetScreenElementProps id = desktop_th4_pp text = <desktop_pp>\n"
		"else\n"
		"SetScreenElementLock id = root_window off\n"
		"CreateScreenElement { type = TextElement parent = root_window id = desktop_th4_pp font = dialog text = <desktop_pp> pos = (320,140) just = [ center top ] scale = 0.9 rgba = [ 128 128 128 120 ] z_priority = 60 }\n"
		"endif\n"
		"endif\n" );
	patch_debut( qb, j, m, "select_skater_hmenu_unfocus",
		"if ScreenElementExists id = desktop_th4_pp\n"
		"DestroyScreenElement id = desktop_th4_pp\n"
		"endif\n" );
	patch_debut( qb, j, m, "level_select_change_level",
		"if GotParam desktop_th4_buy\n"
		"desktop_th4_buy_dialog <...>\n"
		"return\n"
		"endif\n" );
	patch_debut( qb, j, m, "change_clothes", s_debut_habits );
	patch_debut( qb, j, m, "change_deck_to_muska", s_debut_planche );
	// Music keeps going, where it was, through level loads and run starts
	// (desktop, Marcus's call): no stop and pause before a level loads, no
	// skip to the next song when a run starts.
	patch_retire( qb, j, m, "cleanup_before_loading_level", "StopMusic" );
	patch_retire( qb, j, m, "cleanup_before_loading_level", "PauseMusic" );
	patch_retire( qb, j, m, "GameFlow_StartRun", "SkipMusicTrack" );
	if( m.empty()) return NULL;
	return applique( qb, j.back().pos + 1, m );
}

extern "C" int custom_music_index( const char *track_name )
{
	if( !track_name ) return -1;
	const char *p = track_name;
	for( const char *q = track_name; *q; ++q )
		if( *q == '\\' || *q == '/' ) p = q + 1;
	if( strncasecmp( p, "THUGCUSTOM", 10 ) || !isdigit((unsigned char)p[10] )) return -1;
	const int i = atoi( p + 10 );
	return ( i >= 0 && i < s_nb_actives && i < (int)s_pistes.size()) ? i : -1;
}

extern "C" int custom_music_open( int i )
{
	if( i < 0 || i >= (int)s_pistes.size()) return 0;
	const int ok = cm_open( s_pistes[i].chemin.c_str());
	VLOG( "MUS", "custom music: %s %s - %s", ok ? "playing" : "could not open", s_pistes[i].bande.c_str(), s_pistes[i].titre.c_str());
	return ok;
}

// --- Random Names' extra pool --------------------------------------------------
//
// data\custom\names.txt and last-names.txt: one name per line (# comments),
// added to the stock first and last names the Random Names randomizer picks from.
static std::vector<std::string> s_noms_extra[2];	// first names, last names
static bool s_noms_extra_lu = false;

static void noms_fichier( const std::string &chemin, std::vector<std::string> &v )
{
	FILE *f = fopen( chemin.c_str(), "rb" );
	if( !f ) return;
	char l[256];
	while( fgets( l, sizeof( l ), f ))
	{
		size_t n = strlen( l );
		while( n && ( l[n - 1] == '\n' || l[n - 1] == '\r' || l[n - 1] == ' ' || l[n - 1] == '\t' )) l[--n] = 0;
		char *d = l;
		if((unsigned char)d[0] == 0xef && (unsigned char)d[1] == 0xbb && (unsigned char)d[2] == 0xbf ) d += 3;	// UTF-8 mark
		while( *d == ' ' || *d == '\t' ) ++d;
		if( !*d || *d == '#' || strlen( d ) > 40 ) continue;
		// SMITH -> Smith (McX, O'X kept capitalised)
		bool maj = true;
		for( char *q = d; *q; ++q ) if( *q >= 'a' && *q <= 'z' ) { maj = false; break; }
		if( maj )
			for( char *q = d + 1; *q; ++q )
			{
				const char p = q[-1];
				const bool debut = p == '\'' || p == '-' || p == ' ' || ( q - d == 2 && ( d[0] == 'M' && d[1] == 'C' ));
				if( !debut && *q >= 'A' && *q <= 'Z' ) *q = (char)( *q - 'A' + 'a' );
			}
		if( d[0] == 'M' && d[1] == 'c' && d[2] >= 'a' && d[2] <= 'z' && maj ) d[2] = (char)( d[2] - 'a' + 'A' );
		v.push_back( d );
	}
	fclose( f );
}

static void noms_extra_lit( void )
{
	if( s_noms_extra_lu ) return;
	s_noms_extra_lu = true;
	char *base = SDL_GetBasePath();
#ifdef _WIN32
	const std::string dossier = std::string( base ? base : "" ) + "data\\custom\\";
#else
	const std::string dossier = std::string( base ? base : "" ) + "data/custom/";
#endif
	SDL_free( base );
	noms_fichier( dossier + "names.txt", s_noms_extra[0] );
	noms_fichier( dossier + "last-names.txt", s_noms_extra[1] );
	VLOG( "DSK", "random names: %d first names, %d last names in data\\custom", (int)s_noms_extra[0].size(), (int)s_noms_extra[1].size());
}

// famille 0: first names (names.txt), 1: last names (last-names.txt)
extern "C" int desktop_noms_extra_count( int famille )
{
	noms_extra_lit();
	return (int)s_noms_extra[famille ? 1 : 0].size();
}

extern "C" const char *desktop_noms_extra( int famille, int i )
{
	noms_extra_lit();
	const std::vector<std::string> &v = s_noms_extra[famille ? 1 : 0];
	return ( i >= 0 && i < (int)v.size()) ? v[i].c_str() : NULL;
}

// --- Sound Salad's extra pool ----------------------------------------------------
//
// Loose .wav files Marcus adds from other games: data\<anything>\custom\sounds
// (data\thps3\custom\sounds first). Paths go back relative to data, the way
// the engine's File::Open takes them; soundfx.cpp loads one the first time a
// swap lands on it.
static std::vector<std::string> s_sfx_extra;
static bool s_sfx_extra_lu = false;

static bool est_wav( const std::string &n )
{
	if( n.size() <= 4 ) return false;
	std::string e = n.substr( n.size() - 4 );
	for( size_t i = 0; i < e.size(); ++i ) e[i] = (char)tolower((unsigned char)e[i] );
	return e == ".wav";
}

#ifdef _WIN32
static void sfx_extra_parcourt( const std::string &plein, const std::string &rel, int prof )
{
	WIN32_FIND_DATAA d;
	HANDLE h = FindFirstFileA(( plein + "\\*" ).c_str(), &d );
	if( h == INVALID_HANDLE_VALUE ) return;
	do
	{
		const std::string nom = d.cFileName;
		if( nom == "." || nom == ".." || nom.find( '?' ) != std::string::npos ) continue;
		if( d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY ) { if( prof < 3 ) sfx_extra_parcourt( plein + "\\" + nom, rel + "\\" + nom, prof + 1 ); }
		else if( est_wav( nom )) s_sfx_extra.push_back( rel + "\\" + nom );
	}
	while( FindNextFileA( h, &d ));
	FindClose( h );
}
static void sfx_extra_jeux( const std::string &data, std::vector<std::string> &jeux )
{
	WIN32_FIND_DATAA d;
	HANDLE h = FindFirstFileA(( data + "\\*" ).c_str(), &d );
	if( h == INVALID_HANDLE_VALUE ) return;
	do
		if(( d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY ) && strcmp( d.cFileName, "." ) && strcmp( d.cFileName, ".." )) jeux.push_back( d.cFileName );
	while( FindNextFileA( h, &d ));
	FindClose( h );
}
#else
static void sfx_extra_parcourt( const std::string &plein, const std::string &rel, int prof )
{
	DIR *d = opendir( plein.c_str());
	if( !d ) return;
	while( struct dirent *e = readdir( d ))
	{
		const std::string nom = e->d_name;
		if( nom == "." || nom == ".." ) continue;
		struct stat st;
		if( stat(( plein + "/" + nom ).c_str(), &st )) continue;
		if( S_ISDIR( st.st_mode )) { if( prof < 3 ) sfx_extra_parcourt( plein + "/" + nom, rel + "\\" + nom, prof + 1 ); }
		else if( est_wav( nom )) s_sfx_extra.push_back( rel + "\\" + nom );
	}
	closedir( d );
}
static void sfx_extra_jeux( const std::string &data, std::vector<std::string> &jeux )
{
	DIR *d = opendir( data.c_str());
	if( !d ) return;
	while( struct dirent *e = readdir( d ))
		if( e->d_name[0] != '.' ) jeux.push_back( e->d_name );
	closedir( d );
}
#endif

static void sfx_extra_lit( void )
{
	if( s_sfx_extra_lu ) return;
	s_sfx_extra_lu = true;
	char *base = SDL_GetBasePath();
	const std::string data = std::string( base ? base : "" ) + "data";
	SDL_free( base );
	std::vector<std::string> jeux;
	sfx_extra_jeux( data, jeux );
	std::sort( jeux.begin(), jeux.end());
	for( size_t i = 0; i < jeux.size(); ++i )
	{
#ifdef _WIN32
		const std::string plein = data + "\\" + jeux[i] + "\\custom\\sounds";
#else
		const std::string plein = data + "/" + jeux[i] + "/custom/sounds";
#endif
		const size_t avant = s_sfx_extra.size();
		sfx_extra_parcourt( plein, jeux[i] + "\\custom\\sounds", 0 );
		std::sort( s_sfx_extra.begin() + avant, s_sfx_extra.end());
		if( s_sfx_extra.size() > avant )
			VLOG( "SND", "sound salad: %d extra sounds in data\\%s\\custom\\sounds", (int)( s_sfx_extra.size() - avant ), jeux[i].c_str());
	}
}

// THPS3's own sound effects (data\thps3\data\Sounds\<folder>\<name>.wav):
// THPS3 scripts play sounds THUG doesn't have (peds' Smashcake, bail04...).
// soundfx.cpp loads one the first time a script plays it.
#include <map>
static std::map<uint32_t, std::string> s_sfx_th3;
static bool s_sfx_th3_lu = false;

extern "C" const char *desktop_th3_sfx_path( uint32_t checksum )
{
	if( !s_sfx_th3_lu )
	{
		s_sfx_th3_lu = true;
		char *base = SDL_GetBasePath();
		const std::string data = std::string( base ? base : "" ) + "data";
		SDL_free( base );
		const size_t avant = s_sfx_extra.size();
#ifdef _WIN32
		sfx_extra_parcourt( data + "\\thps3\\data\\Sounds", "thps3\\data\\Sounds", 0 );
#else
		sfx_extra_parcourt( data + "/thps3/data/Sounds", "thps3\\data\\Sounds", 0 );
#endif
		for( size_t i = avant; i < s_sfx_extra.size(); ++i )
		{
			const std::string &r = s_sfx_extra[i];
			const size_t b = r.find_last_of( '\\' );
			const std::string nom = r.substr( b + 1, r.size() - b - 5 );
			s_sfx_th3.insert( std::make_pair( crc( nom.c_str()), "@" + r ));
		}
		s_sfx_extra.resize( avant );	// not Sound Salad's pool
		VLOG( "SND", "THPS3 sound effects: %d", (int)s_sfx_th3.size());
	}
	std::map<uint32_t, std::string>::const_iterator i = s_sfx_th3.find( checksum );
	return i == s_sfx_th3.end() ? NULL : i->second.c_str();
}

extern "C" int desktop_sfx_extra_count( void )
{
	sfx_extra_lit();
	return (int)s_sfx_extra.size();
}

extern "C" const char *desktop_sfx_extra_path( int i )
{
	sfx_extra_lit();
	return ( i >= 0 && i < (int)s_sfx_extra.size()) ? s_sfx_extra[i].c_str() : NULL;
}
