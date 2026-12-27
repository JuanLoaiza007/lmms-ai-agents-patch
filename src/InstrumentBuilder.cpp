/*
 * InstrumentBuilder.cpp - compiles instruments written in Faust
 *
 * This file is part of LMMS-IA, a patch for LMMS - https://lmms.io
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "InstrumentBuilder.h"

#include <cmath>
#include <cstdio>
#include <vector>

#include <sndfile.h>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDomDocument>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryDir>

#include "PluginCatalog.h"


namespace
{

const char * const NewPrefix = "urn:lmms-ia";
const int NewVoices = 8;
const float TooLoud = 4;		// 12 dB over full scale
const int Keys[] = { 24, 48, 72 };	// C2, C4 and C6 as LMMS counts them

void say( const QString & text )
{
	fprintf( stdout, "%s\n", text.toUtf8().constData() );
	fflush( stdout );
}
int fail( const QString & text ) { fprintf( stderr, "%s\n", text.toUtf8().constData() ); return EXIT_FAILURE; }

QString readAll( const QString & name )
{
	QFile file( name );
	return file.open( QIODevice::ReadOnly ) ? QString::fromUtf8( file.readAll() ) : QString();
}

// one bar for each key, half of it sounding
QByteArray melody( const QDomElement & track )
{
	QDomDocument doc( "lmms-project" );
	QDomElement root = doc.createElement( "lmms-project" ), head = doc.createElement( "head" ), song = doc.createElement( "song" ), box = doc.createElement( "trackcontainer" );
	root.setAttribute( "version", "1.0" );
	root.setAttribute( "type", "song" );
	root.setAttribute( "creator", "LMMS" );
	root.setAttribute( "creatorversion", "1.2.2" );
	head.setAttribute( "bpm", 120 );
	head.setAttribute( "mastervol", 100 );
	box.setAttribute( "type", "song" );
	doc.appendChild( root );
	root.appendChild( head );
	root.appendChild( song );
	song.appendChild( box );
	QDomElement played = doc.importNode( track, true ).toElement(), pattern = doc.createElement( "pattern" );
	pattern.setAttribute( "type", 1 );
	pattern.setAttribute( "pos", 0 );
	int at = 0;
	for( const int key : Keys )
	{
		QDomElement note = doc.createElement( "note" );
		note.setAttribute( "pos", at );
		note.setAttribute( "key", key );
		note.setAttribute( "len", 96 );
		note.setAttribute( "vol", 100 );
		note.setAttribute( "pan", 0 );
		pattern.appendChild( note );
		at += 192;
	}
	played.appendChild( pattern );
	box.appendChild( played );
	return doc.toByteArray();
}

// says how each note came out; false if it should not be played to anybody
bool listen( const QString & folder, const QString & uri )
{
	QDomDocument doc;
	QString error;
	const QDomElement track = PluginCatalog::track( doc, "carlarack", uri, error );
	QFile song( folder + "/listen.mmp" );
	if( track.isNull() || !song.open( QIODevice::WriteOnly ) ) { fail( error ); return false; }
	song.write( melody( track ) );
	song.close();
	QProcess process;
	const QString wave = folder + "/listen.wav";
	process.start( QCoreApplication::applicationFilePath(), QStringList() << "render" << song.fileName() << "-a" << "-x" << "1" << "-f" << "wav" << "-o" << wave );
	process.waitForFinished( 60000 );
	SF_INFO info = SF_INFO();
	SNDFILE * file = sf_open( wave.toUtf8().constData(), SFM_READ, &info );
	if( file == NULL ) { fail( "it could not be played" ); return false; }
	std::vector<float> samples( info.frames * info.channels );
	const sf_count_t frames = sf_readf_float( file, samples.data(), info.frames );
	sf_close( file );

	bool safe = true, heard = false;
	const char * const names[] = { "C2", "C4", "C6" };
	for( int bar = 0; bar < 3; ++bar )
	{
		const sf_count_t length = 2 * info.samplerate, from = bar * length;		// a bar at 120 bpm
		double sum = 0, peak = 0;
		bool numbers = true;
		for( sf_count_t i = from * info.channels; i < qMin( from + length, frames ) * info.channels; ++i )
		{
			numbers = numbers && std::isfinite( samples[i] );
			peak = std::max( peak, double( std::fabs( samples[i] ) ) );
			sum += double( samples[i] ) * samples[i];
		}
		say( QString( "  %1: peak %2, average %3" ).arg( names[bar] ).arg( peak, 0, 'f', 3 ).arg( std::sqrt( sum / ( length * info.channels ) ), 0, 'f', 3 ) );
		safe = safe && numbers && peak <= TooLoud;
		heard = heard || peak > 0.0005;
	}
	if( !safe ) { fail( "it is too loud or its output is not a number; it was not installed" ); }
	else if( !heard ) { fail( "it makes no sound; it was not installed. It needs \"freq\", \"gain\" and \"gate\"" ); }
	return safe && heard;
}

// the new folder takes the place of the old one in two renames
bool install( const QString & built, const QString & name )
{
	const QString home = QDir::homePath() + "/.lv2/";
	QDir().mkpath( home );
	const QFileInfo current( home + name );
	const QString place = current.exists() ? current.canonicalFilePath() : home + name;
	const QString incoming = place + ".new", old = place + ".old";
	QDir( incoming ).removeRecursively();
	QDir( old ).removeRecursively();
	QDir().mkpath( incoming );
	for( const QFileInfo & file : QDir( built ).entryInfoList( QDir::Files ) )
	{
		if( !QFile::copy( file.filePath(), incoming + "/" + file.fileName() ) ) { return false; }
	}
	if( QFileInfo::exists( place ) && !QDir().rename( place, old ) ) { return false; }
	if( !QDir().rename( incoming, place ) )
	{
		QDir().rename( old, place );
		return false;
	}
	QDir( old ).removeRecursively();
	return true;
}

int build( const QFileInfo & source )
{
	const QString name = source.completeBaseName(), code = readAll( source.filePath() );
	if( code.isEmpty() ) { return fail( source.filePath() + ": it cannot be read or is empty" ); }
	static const QRegularExpression plain( "^[A-Za-z][A-Za-z0-9_]*$" );
	if( !plain.match( name ).hasMatch() ) { return fail( source.fileName() + ": name it with letters, digits and _ only" ); }

	// a rebuilt instrument is the same one for the songs that use it
	QString prefix = NewPrefix;
	int voices = NewVoices;
	const PluginCatalog::Lv2 current = PluginCatalog::lv2( name );
	if( !current.uri.isEmpty() )
	{
		prefix = current.uri.section( '/', 0, -2 );
		for( const PluginCatalog::Knob & knob : current.knobs ) { if( knob.symbol == "polyphony" ) { voices = qRound( knob.high ); } }
	}
	static const QRegularExpression declared( "\\[nvoices:\\s*(\\d+)\\]" );
	const QRegularExpressionMatch match = declared.match( code );
	if( match.hasMatch() ) { voices = match.captured( 1 ).toInt(); }

	QTemporaryDir work;
	const QString folder = work.path() + "/src";
	QDir().mkpath( folder );
	for( const QFileInfo & file : source.dir().entryInfoList( QDir::Files ) ) { QFile::link( file.absoluteFilePath(), folder + "/" + file.fileName() ); }
	QProcess faust;
	faust.setWorkingDirectory( folder );
	faust.setProcessChannelMode( QProcess::MergedChannels );
	faust.start( "faust2lv2", QStringList() << "-novoicectrls" << "-notuning" << "-nomidisync" << "-nvoices" << QString::number( voices ) <<
		"-uri-prefix" << prefix << source.fileName() );
	if( !faust.waitForStarted() ) { return fail( "faust2lv2 was not found: install Faust" ); }
	faust.waitForFinished( 180000 );
	const QString bundle = work.path() + "/lv2/" + name + ".lv2", library = name + ".so";
	QDir().mkpath( work.path() + "/lv2" );
	if( !QDir().rename( folder + "/" + name + ".lv2", bundle ) || !QFileInfo::exists( bundle + "/" + library ) )
	{
		const QStringList lines = QString::fromUtf8( faust.readAll() ).trimmed().split( '\n' );
		const QStringList errors = lines.filter( QRegularExpression( "error", QRegularExpression::CaseInsensitiveOption ) );
		return fail( ( errors.isEmpty() ? lines : errors ).join( '\n' ) );
	}

	// an open LMMS keeps the library it loaded: another name makes it load this one
	QFile binary( bundle + "/" + library );
	if( !binary.open( QIODevice::ReadOnly ) ) { return fail( library + ": cannot be read" ); }
	const QString unique = name + "-" + QCryptographicHash::hash( binary.readAll(), QCryptographicHash::Sha1 ).toHex().left( 8 ) + ".so";
	binary.close();
	QFile::rename( bundle + "/" + library, bundle + "/" + unique );
	for( const QString & file : QStringList( { "manifest.ttl", name + ".ttl" } ) )
	{
		QString described = readAll( bundle + "/" + file );
		QFile out( bundle + "/" + file );
		if( described.isEmpty() || !out.open( QIODevice::WriteOnly ) ) { continue; }
		out.write( described.replace( "<" + library + ">", "<" + unique + ">" ).toUtf8() );
	}

	say( name + ": " + prefix + "/" + name + QString( ", %1 voices" ).arg( voices ) );
	const QByteArray path = qgetenv( "LV2_PATH" );
	qputenv( "LV2_PATH", ( work.path() + "/lv2:/usr/local/lib/lv2:/usr/lib/lv2" ).toUtf8() );	// not the installed one
	const bool good = listen( work.path(), prefix + "/" + name );
	path.isEmpty() ? (void) qunsetenv( "LV2_PATH" ) : (void) qputenv( "LV2_PATH", path );
	if( !good ) { return EXIT_FAILURE; }
	if( !install( bundle, name + ".lv2" ) ) { return fail( "it could not be installed in ~/.lv2" ); }
	say( "installed" );
	return EXIT_SUCCESS;
}

}	// namespace


int InstrumentBuilder::commandLine( const QStringList & files )
{
	if( files.isEmpty() ) { return fail( "usage: instrument <file.dsp> ..." ); }
	int result = EXIT_SUCCESS;
	for( const QString & file : files ) { if( build( QFileInfo( file ) ) != EXIT_SUCCESS ) { result = EXIT_FAILURE; } }
	return result;
}
